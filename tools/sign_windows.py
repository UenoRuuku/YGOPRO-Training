"""Sign Windows builds with an explicitly selected certificate; never change trust stores."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_TIMESTAMP = "http://timestamp.digicert.com"


class SigningError(RuntimeError):
    pass


def normalize_thumbprint(value: str) -> str:
    value = re.sub(r"\s", "", value).upper()
    if not re.fullmatch(r"[0-9A-F]{40}", value):
        raise SigningError("Set YGOPRO_SIGN_CERT_SHA1 to the 40-digit thumbprint of your code-signing certificate.")
    return value


def find_signtool(override: str | None = None) -> Path:
    if override:
        path = Path(override).expanduser().resolve()
        if not path.is_file():
            raise SigningError(f"SignTool does not exist: {path}")
        return path
    sdk = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Windows Kits/10/bin"
    arch = "arm64" if platform.machine().lower() in ("arm64", "aarch64") else "x64"
    candidates = list(sdk.glob(f"*/{arch}/signtool.exe"))
    if not candidates:
        raise SigningError("Install the Windows SDK Signing Tools, or set YGOPRO_SIGNTOOL to signtool.exe.")
    return max(candidates, key=lambda p: tuple(int(n) for n in re.findall(r"\d+", p.parents[1].name)))


def powershell_json(script: str, **values: str) -> dict:
    env = os.environ.copy()
    env.update(values)
    prefix = "$ErrorActionPreference = 'Stop'; [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false); "
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", prefix + script],
        env=env, capture_output=True, encoding="utf-8", errors="replace", timeout=60,
    )
    if result.returncode:
        raise SigningError("Certificate/signature inspection failed: " + result.stderr.strip())
    return json.loads(result.stdout.lstrip("\ufeff").strip())


def inspect_certificate(thumbprint: str, store: str) -> dict:
    # All values enter through the environment, not generated PowerShell expressions.
    return powershell_json(r"""
$path = 'Cert:\' + $env:YGOPRO_SIGN_STORE + '\My\' + $env:YGOPRO_SIGN_THUMBPRINT;
$cert = Get-Item -LiteralPath $path;
$chain = [Security.Cryptography.X509Certificates.X509Chain]::new();
try {
    $chain.ChainPolicy.RevocationMode = [Security.Cryptography.X509Certificates.X509RevocationMode]::NoCheck;
    [void]$chain.ChainPolicy.ApplicationPolicy.Add([Security.Cryptography.Oid]::new('1.3.6.1.5.5.7.3.3'));
    $trusted = $chain.Build($cert);
    $subjects = @($chain.ChainElements | ForEach-Object { $_.Certificate.Subject });
    [pscustomobject]@{
        subject = $cert.Subject;
        issuer = $cert.Issuer;
        thumbprint = $cert.Thumbprint;
        private_key = $cert.HasPrivateKey;
        valid_now = ((Get-Date) -ge $cert.NotBefore -and (Get-Date) -lt $cert.NotAfter);
        code_signing = ('1.3.6.1.5.5.7.3.3' -in @($cert.EnhancedKeyUsageList | ForEach-Object { $_.ObjectId }));
        trusted = $trusted;
        chain_subjects = $subjects;
    } | ConvertTo-Json -Compress;
} finally { $chain.Dispose(); }
""", YGOPRO_SIGN_STORE=store, YGOPRO_SIGN_THUMBPRINT=thumbprint)


def validate_certificate(cert: dict, thumbprint: str) -> None:
    if cert.get("thumbprint", "").upper() != thumbprint:
        raise SigningError("The selected certificate does not match the requested thumbprint.")
    if not cert.get("private_key"):
        raise SigningError("The selected certificate has no accessible private key.")
    if not cert.get("code_signing") or not cert.get("valid_now"):
        raise SigningError("The selected certificate must be valid and have the Code Signing usage.")
    if cert.get("subject") == cert.get("issuer"):
        raise SigningError("A self-signed certificate is not suitable for public distribution.")
    chain_names = " ".join(cert.get("chain_subjects", []))
    if re.search(r"test[ -]?only|test root", chain_names, re.IGNORECASE):
        raise SigningError("The selected certificate belongs to a test CA; use a publicly trusted code-signing certificate.")
    if not cert.get("trusted"):
        raise SigningError("Windows cannot validate the selected code-signing certificate chain.")


def inspect_signature(path: Path) -> dict:
    return powershell_json(r"""
$sig = Get-AuthenticodeSignature -LiteralPath $env:YGOPRO_SIGN_TARGET;
[pscustomobject]@{
    status = $sig.Status.ToString();
    thumbprint = $sig.SignerCertificate.Thumbprint;
    timestamped = ($null -ne $sig.TimeStamperCertificate);
} | ConvertTo-Json -Compress;
""", YGOPRO_SIGN_TARGET=str(path))


def run_signtool(command: list[str]) -> None:
    result = subprocess.run(command, timeout=180)
    if result.returncode:
        raise SigningError(f"SignTool {command[1]} failed (exit {result.returncode}); the original EXE was preserved.")


def sign_executable(target: Path, tool: Path, thumbprint: str, store: str, timestamp: str) -> None:
    target = target.resolve()
    if not target.is_file() or target.suffix.lower() != ".exe":
        raise SigningError(f"Expected an existing .exe file: {target}")
    with target.open("rb") as source:
        if source.read(2) != b"MZ":
            raise SigningError("The target is not a Windows executable.")
    parsed = urlsplit(timestamp)
    if parsed.scheme not in ("http", "https") or not parsed.hostname or parsed.username or parsed.password or parsed.fragment:
        raise SigningError("The RFC 3161 timestamp server must be an HTTP(S) URL without credentials or a fragment.")
    before = hashlib.sha256(target.read_bytes()).digest()
    # Sign and verify a sibling copy. A missing timestamp, invalid signature, or
    # failed signing service must never overwrite the existing build output.
    with tempfile.NamedTemporaryFile(prefix=target.stem + ".signing-", suffix=".exe", dir=target.parent, delete=False) as temp:
        signed = Path(temp.name)
    try:
        shutil.copy2(target, signed)
        command = [str(tool), "sign", "/s", "My", "/sha1", thumbprint,
                   "/fd", "SHA256", "/tr", timestamp, "/td", "SHA256", "/d", "YGOPro Training"]
        if store == "LocalMachine":
            command.append("/sm")
        run_signtool(command + [str(signed)])
        run_signtool([str(tool), "verify", "/pa", "/all", "/v", str(signed)])
        signature = inspect_signature(signed)
        if signature.get("status") != "Valid" or signature.get("thumbprint", "").upper() != thumbprint:
            raise SigningError("Signature verification did not confirm the requested signer; the original EXE was preserved.")
        if not signature.get("timestamped"):
            raise SigningError("A verified timestamp is required; the original EXE was preserved.")
        if hashlib.sha256(target.read_bytes()).digest() != before:
            raise SigningError("The build output changed during signing; refusing to replace it.")
        signed.replace(target)
    finally:
        signed.unlink(missing_ok=True)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", nargs="?", type=Path, default=ROOT / "bin/release/x64/YGO-PRO-Training.exe")
    parser.add_argument("--certificate", default=os.environ.get("YGOPRO_SIGN_CERT_SHA1", ""), help="Installed certificate thumbprint; no private key is exported.")
    parser.add_argument("--store", choices=["CurrentUser", "LocalMachine"], default=os.environ.get("YGOPRO_SIGN_CERT_STORE", "CurrentUser"))
    parser.add_argument("--signtool", default=os.environ.get("YGOPRO_SIGNTOOL"))
    parser.add_argument("--timestamp", default=os.environ.get("YGOPRO_SIGN_TIMESTAMP_URL", DEFAULT_TIMESTAMP))
    parser.add_argument("--check", action="store_true", help="Check the certificate and SDK without signing or modifying any files.")
    args = parser.parse_args(argv)
    try:
        if sys.platform != "win32":
            raise SigningError("Windows signing must run on Windows with the Windows SDK installed.")
        if args.store not in ("CurrentUser", "LocalMachine"):
            raise SigningError("YGOPRO_SIGN_CERT_STORE must be CurrentUser or LocalMachine.")
        thumbprint = normalize_thumbprint(args.certificate)
        tool = find_signtool(args.signtool)
        cert = inspect_certificate(thumbprint, args.store)
        validate_certificate(cert, thumbprint)
        print("Code-signing certificate:", cert["subject"], flush=True)
        print("SignTool:", tool, flush=True)
        if args.check:
            print("Signing preflight passed; no files were modified.")
            return 0
        sign_executable(args.target, tool, thumbprint, args.store, args.timestamp)
        print("Signed and verified:", args.target.resolve(), flush=True)
        return 0
    except (SigningError, OSError, ValueError, subprocess.TimeoutExpired) as error:
        print("SIGNING FAILED:", error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
