"""Verify the executable's actual Windows icon resources against the tracked ICO."""
from pathlib import Path
import argparse
import ctypes
import os
import struct

ROOT = Path(__file__).resolve().parent.parent
ICON = ROOT / "resource/gframe/ygopro.ico"


def icon_entries(data):
    if len(data) < 6:
        raise ValueError("Truncated ICO header")
    reserved, kind, count = struct.unpack_from("<HHH", data)
    if reserved or kind != 1 or not count or len(data) < 6 + count * 16:
        raise ValueError("Invalid ICO directory")
    entries = []
    for index in range(count):
        offset = 6 + index * 16
        size, start = struct.unpack_from("<II", data, offset + 8)
        if not size or start < 6 + count * 16 or start + size > len(data):
            raise ValueError("Invalid ICO image bounds")
        entries.append((data[offset:offset + 12], data[start:start + size]))
    return entries


def verify_icon(executable, icon=ICON):
    if os.name != "nt":
        raise RuntimeError("Windows icon resource verification requires Windows")
    expected = icon_entries(Path(icon).read_bytes())
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.LoadLibraryExW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint32]
    kernel.LoadLibraryExW.restype = ctypes.c_void_p
    kernel.FindResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    kernel.FindResourceW.restype = ctypes.c_void_p
    kernel.SizeofResource.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    kernel.SizeofResource.restype = ctypes.c_uint32
    kernel.LoadResource.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    kernel.LoadResource.restype = ctypes.c_void_p
    kernel.LockResource.argtypes = [ctypes.c_void_p]
    kernel.LockResource.restype = ctypes.c_void_p
    kernel.FreeLibrary.argtypes = [ctypes.c_void_p]
    kernel.FreeLibrary.restype = ctypes.c_int
    # Load as data only; never run executable code or its initializers.
    module = kernel.LoadLibraryExW(str(Path(executable).resolve()), None, 0x2)
    if not module:
        raise OSError(ctypes.get_last_error(), "Cannot read executable resources: " + str(executable))

    def resource(kind, identifier):
        info = kernel.FindResourceW(module, identifier, kind)
        if not info:
            raise ValueError("Missing Windows icon resource " + str(identifier) + "; rebuild using tools/build_windows.py")
        size = kernel.SizeofResource(module, info)
        data = kernel.LockResource(kernel.LoadResource(module, info))
        if not size or not data:
            raise ValueError("Unreadable Windows icon resource")
        return ctypes.string_at(data, size)

    try:
        group = resource(14, 1)  # RT_GROUP_ICON, resource ID used by Game::SetWindowsIcon.
        if len(group) < 6 or struct.unpack_from("<HHH", group) != (0, 1, len(expected)) or len(group) < 6 + 14 * len(expected):
            raise ValueError("Executable icon directory does not match resource/gframe/ygopro.ico; rebuild")
        for index, (header, image) in enumerate(expected):
            offset = 6 + index * 14
            identifier = struct.unpack_from("<H", group, offset + 12)[0]
            actual = resource(3, identifier)
            actual_header = group[offset:offset + 12]
            # RC normalizes an ICO's unspecified planes (0) to one plane.
            planes = struct.unpack_from("<H", header, 4)[0]
            normalized = header[:4] + struct.pack("<H", planes or 1) + header[6:]
            if actual_header not in (header, normalized):
                raise ValueError("Executable icon metadata mismatch at image " + str(index) + "; rebuild")
            if actual != image:
                raise ValueError("Executable icon image " + str(index) + " does not match resource/gframe/ygopro.ico; rebuild")
    finally:
        kernel.FreeLibrary(module)
    return [(header[0] or 256, header[1] or 256) for header, _ in expected]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    try:
        sizes = verify_icon(args.executable)
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))
    print("Verified embedded icon: " + ", ".join(str(w) + "x" + str(h) for w, h in sizes))


if __name__ == "__main__":
    main()
