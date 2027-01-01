"""Check native publication semantics in the isolated installed-content fixture."""
import os
from pathlib import Path
import stat
import tempfile


def _windows_dacl(path):
    import ctypes as c

    api = c.WinDLL("advapi32", use_last_error=True)
    dacl_information = 4
    needed = c.c_ulong()
    api.GetFileSecurityW(str(path), dacl_information, None, 0, c.byref(needed))
    if not needed.value:
        raise c.WinError(c.get_last_error())
    descriptor = c.create_string_buffer(needed.value)
    if not api.GetFileSecurityW(str(path), dacl_information, descriptor,
                                len(descriptor), c.byref(needed)):
        raise c.WinError(c.get_last_error())
    present, acl, defaulted = c.c_int(), c.c_void_p(), c.c_int()
    if not api.GetSecurityDescriptorDacl(descriptor, c.byref(present),
                                         c.byref(acl), c.byref(defaulted)):
        raise c.WinError(c.get_last_error())
    if not present.value or not acl.value:
        raise AssertionError(f"Missing Windows access controls on {path.name}")
    return descriptor.raw


def protected_output(path: Path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
        return False
    if os.name != "nt":
        return info.st_mode & 0o077 == 0
    # Windows inherits access rules when creating the staged file in the
    # destination directory. Mode bits do not describe the Windows ACL.
    if info.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        return False
    handle, probe = tempfile.mkstemp(dir=path.parent)
    os.close(handle)
    try:
        return _windows_dacl(path) == _windows_dacl(probe)
    finally:
        os.unlink(probe)
