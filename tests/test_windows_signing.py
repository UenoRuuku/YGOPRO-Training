"""Signing workflow tests never use a private key or change certificate trust."""
from contextlib import ExitStack
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools import sign_windows as signing

THUMBPRINT = "A" * 40


def certificate(**changes):
    value = dict(subject="CN=Example Publisher", issuer="CN=Example Public CA",
                 thumbprint=THUMBPRINT, private_key=True, valid_now=True,
                 code_signing=True, trusted=True, chain_subjects=["CN=Example Public CA"])
    value.update(changes)
    return value


class WindowsSigningTests(unittest.TestCase):
    def setUp(self):
        self.scratch_root = (signing.ROOT / "build-tools").resolve()
        self.scratch_root.mkdir(exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="sign-test-", dir=self.scratch_root)
        self.directory = Path(self.temp.name).resolve()
        self.target = self.directory / "YGO-PRO-Training.exe"
        self.original = b"MZoriginal executable"
        self.target.write_bytes(self.original)

    def tearDown(self):
        # Only clean the explicitly created test directory inside build-tools.
        self.assertEqual(self.directory.parent, self.scratch_root)
        self.assertTrue(self.directory.name.startswith("sign-test-"))
        self.temp.cleanup()

    def signature(self, **changes):
        value = dict(status="Valid", thumbprint=THUMBPRINT, timestamped=True)
        value.update(changes)
        return value

    def invoke(self):
        signing.sign_executable(self.target, Path("signtool.exe"), THUMBPRINT,
                                "LocalMachine", signing.DEFAULT_TIMESTAMP)

    def assert_preserved(self):
        self.assertEqual(self.target.read_bytes(), self.original)
        self.assertEqual(list(self.directory.iterdir()), [self.target])

    def test_thumbprint_is_explicit_and_cannot_contain_commands(self):
        for value in ("", "a" * 39, "a" * 41, "A; Write-Host unsafe"):
            with self.assertRaises(signing.SigningError):
                signing.normalize_thumbprint(value)
        self.assertEqual(signing.normalize_thumbprint("aa " * 20), THUMBPRINT)

    def test_certificate_requires_valid_code_signing_key_and_chain(self):
        signing.validate_certificate(certificate(), THUMBPRINT)
        for field in ("private_key", "valid_now", "code_signing", "trusted"):
            with self.subTest(field=field), self.assertRaises(signing.SigningError):
                signing.validate_certificate(certificate(**{field: False}), THUMBPRINT)
        with self.assertRaises(signing.SigningError):
            signing.validate_certificate(certificate(thumbprint="B" * 40), THUMBPRINT)

    def test_self_signed_and_enterprise_test_certificates_are_rejected(self):
        for cert in (certificate(issuer="CN=Example Publisher"),
                     certificate(chain_subjects=["CN=Chiansec Testonly RootCA 2022-G2"])):
            with self.assertRaises(signing.SigningError):
                signing.validate_certificate(cert, THUMBPRINT)

    def test_check_does_not_sign_or_mutate_an_executable(self):
        with patch.object(signing.sys, "platform", "win32"), \
             patch.object(signing, "find_signtool", return_value=Path("signtool.exe")), \
             patch.object(signing, "inspect_certificate", return_value=certificate()), \
             patch.object(signing, "sign_executable") as sign:
            self.assertEqual(signing.main([str(self.target), "--certificate", THUMBPRINT, "--check"]), 0)
            sign.assert_not_called()
        self.assert_preserved()

    def test_missing_certificate_does_not_fall_back_to_unsigned_success(self):
        with patch.object(signing.sys, "platform", "win32"), \
             patch.object(signing, "inspect_certificate") as inspect:
            self.assertEqual(signing.main(["--certificate", ""]), 1)
            inspect.assert_not_called()
        self.assert_preserved()

    def test_success_verifies_sha256_timestamp_and_signer_before_replace(self):
        commands = []
        def run(command):
            commands.append(command)
            if command[1] == "sign":
                Path(command[-1]).write_bytes(self.original + b"signature")
            self.assertEqual(self.target.read_bytes(), self.original)
        with patch.object(signing, "run_signtool", side_effect=run), \
             patch.object(signing, "inspect_signature", return_value=self.signature()):
            self.invoke()
        self.assertEqual([command[1] for command in commands], ["sign", "verify"])
        command = commands[0]
        for option, value in (("/sha1", THUMBPRINT), ("/fd", "SHA256"),
                              ("/td", "SHA256"), ("/tr", signing.DEFAULT_TIMESTAMP)):
            self.assertEqual(command[command.index(option) + 1], value)
        self.assertIn("/sm", command)
        self.assertNotIn("/a", command)
        self.assertEqual(commands[1][2:5], ["/pa", "/all", "/v"])
        self.assertEqual(self.target.read_bytes(), self.original + b"signature")
        self.assertEqual(list(self.directory.iterdir()), [self.target])

    def test_failed_sign_or_verify_keeps_original_and_cleans_temp_file(self):
        for failure in (1, 2):
            calls = 0
            def run(command):
                nonlocal calls
                calls += 1
                Path(command[-1]).write_bytes(b"MZpartially signed file")
                if calls == failure:
                    raise signing.SigningError("Simulated service/verification failure")
            with self.subTest(failure=failure), \
                 patch.object(signing, "run_signtool", side_effect=run), \
                 self.assertRaises(signing.SigningError):
                self.invoke()
            self.assert_preserved()

    def test_missing_timestamp_wrong_signer_or_untrusted_signature_keeps_original(self):
        for signature in (self.signature(timestamped=False), self.signature(thumbprint="B" * 40),
                          self.signature(status="NotTrusted")):
            with self.subTest(signature=signature), \
                 patch.object(signing, "run_signtool"), \
                 patch.object(signing, "inspect_signature", return_value=signature), \
                 self.assertRaises(signing.SigningError):
                self.invoke()
            self.assert_preserved()

    def test_concurrent_rebuild_is_not_overwritten(self):
        def run(command):
            if command[1] == "verify":
                self.target.write_bytes(b"MZnewer build output")
        with patch.object(signing, "run_signtool", side_effect=run), \
             patch.object(signing, "inspect_signature", return_value=self.signature()), \
             self.assertRaises(signing.SigningError):
            self.invoke()
        self.assertEqual(self.target.read_bytes(), b"MZnewer build output")
        self.assertEqual(list(self.directory.iterdir()), [self.target])

    def test_non_executable_and_invalid_timestamp_are_rejected_before_signing(self):
        for timestamp in ("file:///tmp/timestamp", "https://user:password@example.org", "https://example.org/#fragment"):
            with self.subTest(timestamp=timestamp), \
                 patch.object(signing, "run_signtool") as run, \
                 self.assertRaises(signing.SigningError):
                signing.sign_executable(self.target, Path("signtool.exe"), THUMBPRINT,
                                        "CurrentUser", timestamp)
            run.assert_not_called()
        self.target.write_bytes(b"not a PE executable")
        with patch.object(signing, "run_signtool") as run, self.assertRaises(signing.SigningError):
            self.invoke()
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
