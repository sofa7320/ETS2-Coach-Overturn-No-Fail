#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Read-only live verification: confirm the in-memory patch inside a running
eurotrucks2.exe process.  Uses only OpenProcess(PROCESS_VM_READ) +
ReadProcessMemory; nothing is written."""
import ctypes
import os
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_64

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
TH32CS_SNAPPROCESS = 0x2
TH32CS_SNAPMODULE = 0x8
TH32CS_SNAPMODULE32 = 0x10
MAX_PATH = 260
PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", ctypes.c_uint32),
        ("cntUsage", ctypes.c_uint32),
        ("th32ProcessID", ctypes.c_uint32),
        ("th32DefaultHeapID", ctypes.c_void_p),
        ("th32ModuleID", ctypes.c_uint32),
        ("cntThreads", ctypes.c_uint32),
        ("th32ParentProcessID", ctypes.c_uint32),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", ctypes.c_uint32),
        ("szExeFile", ctypes.c_wchar * MAX_PATH),
    ]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", ctypes.c_uint32),
        ("th32ModuleID", ctypes.c_uint32),
        ("th32ProcessID", ctypes.c_uint32),
        ("GlblcntUsage", ctypes.c_uint32),
        ("ProccntUsage", ctypes.c_uint32),
        ("modBaseAddr", ctypes.c_void_p),
        ("modBaseSize", ctypes.c_uint32),
        ("hModule", ctypes.c_void_p),
        ("szModule", ctypes.c_wchar * 256),
        ("szExePath", ctypes.c_wchar * MAX_PATH),
    ]


def find_pid(name):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap == -1:
        return None
    entry = PROCESSENTRY32W()
    entry.dwSize = ctypes.sizeof(entry)
    ok = k32.Process32FirstW(snap, ctypes.byref(entry))
    pid = None
    while ok:
        if entry.szExeFile.lower() == name.lower():
            pid = entry.th32ProcessID
            break
        ok = k32.Process32NextW(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return pid


def module_base(pid, name):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    if snap == -1:
        return None, None
    entry = MODULEENTRY32W()
    entry.dwSize = ctypes.sizeof(entry)
    ok = k32.Module32FirstW(snap, ctypes.byref(entry))
    base = size = None
    while ok:
        if entry.szModule.lower() == name.lower():
            base = entry.modBaseAddr
            size = entry.modBaseSize
            break
        ok = k32.Module32NextW(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return base, size


def rpm(handle, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t(0)
    if not k32.ReadProcessMemory(handle, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        raise OSError(ctypes.get_last_error(), "ReadProcessMemory failed")
    return buf.raw[:got.value]


def main():
    pid = find_pid("eurotrucks2.exe")
    if not pid:
        print("eurotrucks2.exe is not running")
        return 1
    base, size = module_base(pid, "eurotrucks2.exe")
    print("pid=%d base=0x%X size=0x%X" % (pid, base or 0, size or 0))
    handle = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
    if not handle:
        print("OpenProcess failed:", ctypes.get_last_error())
        return 2
    try:
        branch = base + 0x5AC0BF
        code = rpm(handle, branch - 16, 40)
        print("bytes @ branch-0x10:", code.hex())
        md = Cs(CS_ARCH_X86, CS_MODE_64)
        print("disassembly:")
        for insn in md.disasm(code, branch - 16):
            mark = "  <== branch" if insn.address == branch else ""
            print("  0x%X  %-18s %s %s%s" % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str, mark))
        b = rpm(handle, branch, 2)
        print("branch bytes:", b.hex(), "(expected eb27 if patched)")
        try:
            s = rpm(handle, base + 0x22B57D8, 32)
            print("string:", s.split(b"\x00")[0])
        except OSError as e:
            print("string read failed:", e)
        return 0 if b == b"\xeb\x27" else 3
    finally:
        k32.CloseHandle(handle)


if __name__ == "__main__":
    sys.exit(main())
