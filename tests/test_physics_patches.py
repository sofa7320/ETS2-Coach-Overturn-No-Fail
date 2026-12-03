#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Offline validation of the normal-overturn physics patches.

Maps eurotrucks2.exe into a private section-mapped buffer and calls the
production physics patcher through the test DLL.  No game file or process is
touched.
"""
import ctypes
import hashlib
import os
import sys

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
EXE = os.path.join(ROOT, "eurotrucks2.exe")
DLL = os.path.join(ROOT, "build", "ets2_coach_hook_normal_overturn_test.dll")

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.VirtualAlloc.restype = ctypes.c_void_p
k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
k32.VirtualFree.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32]

MEM_COMMIT = 0x1000
MEM_RESERVE = 0x2000
MEM_RELEASE = 0x8000
PAGE_READWRITE = 0x04

if not os.path.exists(EXE):
    print("eurotrucks2.exe not found at:", EXE)
    print("Copy the game's eurotrucks2.exe into the repository root.")
    sys.exit(2)

if not os.path.exists(DLL):
    print("normal-overturn test DLL not found at:", DLL)
    print("Run build.ps1 first.")
    sys.exit(2)


class PatchResult(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_uint32),
        ("rva", ctypes.c_uint32),
        ("orig", ctypes.c_uint32),
        ("new_value", ctypes.c_uint32),
    ]


class PhysicsResult(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_uint32),
        ("b1", PatchResult),
        ("b2", PatchResult),
        ("b3", PatchResult),
    ]


def map_image(data):
    pe = pefile.PE(data=data, fast_load=True)
    size = pe.OPTIONAL_HEADER.SizeOfImage
    buf = k32.VirtualAlloc(None, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
    if not buf:
        raise OSError("VirtualAlloc failed")
    ctypes.memset(buf, 0, size)
    ctypes.memmove(buf, data, min(pe.OPTIONAL_HEADER.SizeOfHeaders, len(data)))
    for s in pe.sections:
        raw = data[s.PointerToRawData:s.PointerToRawData + s.SizeOfRawData]
        if raw:
            ctypes.memmove(buf + s.VirtualAddress, raw, len(raw))
    return buf, size, pe


def write_bytes(addr, rva, blob):
    ctypes.memmove(addr + rva, blob, len(blob))


def main():
    print("exe:", EXE)
    print("sha256:", hashlib.sha256(open(EXE, "rb").read()).hexdigest())
    dll = ctypes.WinDLL(DLL)
    dll.ets2_hook_test_apply_physics.restype = ctypes.c_uint32
    dll.ets2_hook_test_apply_physics.argtypes = [ctypes.c_void_p, ctypes.POINTER(PhysicsResult)]
    dll.ets2_hook_test_physics_struct_size.restype = ctypes.c_uint32
    size_dll = dll.ets2_hook_test_physics_struct_size()
    print("physics_result size: dll=%d python=%d" % (size_dll, ctypes.sizeof(PhysicsResult)))
    assert size_dll == ctypes.sizeof(PhysicsResult)

    data = open(EXE, "rb").read()
    failures = []

    # ---- test 1: pristine image gets all three physics patches ----
    buf, size, pe = map_image(data)
    before = ctypes.string_at(buf, size)
    r = PhysicsResult()
    st = dll.ets2_hook_test_apply_physics(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    diffs = [i for i in range(size) if before[i] != after[i]]
    print("\n[physics 1 pristine] aggregate=%d (expect 1=ALL)" % st)
    for name in ("b1", "b2", "b3"):
        x = getattr(r, name)
        print("   %s state=%d rva=0x%X orig=0x%X new=0x%X"
              % (name, x.state, x.rva, x.orig, x.new_value))
    expect = {
        "b1": (1, 0x5D63CF, 0x01, 0x00),
        "b2": (1, 0x624F82, 0x0F, 0xE9),
        "b3": (1, 0x853F31, 0x74, 0xEB),
    }
    ok = (st == 1 and r.state == 1)
    for name, (state, rva, orig, new) in expect.items():
        x = getattr(r, name)
        if (x.state, x.rva, x.orig, x.new_value) != (state, rva, orig, new):
            ok = False
            failures.append("%s expected %r got %r" % (
                name, (state, rva, orig, new),
                (x.state, x.rva, x.orig, x.new_value)))
    if after[0x5D63CE:0x5D63D0] != b"\xB2\x00":
        ok = False; failures.append("b1 bytes wrong")
    if after[0x624F82:0x624F88] != b"\xE9\x19\x01\x00\x00\x90":
        ok = False; failures.append("b2 bytes wrong")
    if after[0x853F31:0x853F33] != b"\xEB\x27":
        ok = False; failures.append("b3 bytes wrong")
    print("   b1 bytes:", after[0x5D63CE:0x5D63D0].hex(" "))
    print("   b2 bytes:", after[0x624F82:0x624F88].hex(" "))
    print("   b3 bytes:", after[0x853F31:0x853F33].hex(" "))
    print("   diff bytes:", [hex(x) for x in diffs])
    if diffs != [0x5D63CF, 0x624F82, 0x624F83, 0x624F84, 0x624F85, 0x624F87, 0x853F31]:
        ok = False; failures.append("unexpected diff set: %r" % [hex(x) for x in diffs])
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    for rva, n in ((0x5D63CE, 2), (0x624F82, 6), (0x853F31, 2)):
        ins = list(md.disasm(after[rva:rva + n], 0x140000000 + rva))
        print("   disasm 0x%X:" % rva, ["%s %s" % (i.mnemonic, i.op_str) for i in ins])
    print("   PASS" if ok else "   FAIL")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 2: second run is idempotent ----
    buf, size, pe = map_image(data)
    before = ctypes.string_at(buf, size)
    r1 = PhysicsResult(); dll.ets2_hook_test_apply_physics(buf, ctypes.byref(r1))
    mid = ctypes.string_at(buf, size)
    r2 = PhysicsResult(); st2 = dll.ets2_hook_test_apply_physics(buf, ctypes.byref(r2))
    after = ctypes.string_at(buf, size)
    ok = (st2 == 1 and r2.state == 1 and mid == after and
          r2.b1.state == 2 and r2.b2.state == 2 and r2.b3.state == 2)
    print("\n[physics 2 idempotent] state=%d b1/b2/b3=%d/%d/%d stable=%s %s"
          % (st2, r2.b1.state, r2.b2.state, r2.b3.state, mid == after,
             "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("physics 2 idempotent failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 3: missing B2 anchor -> partial, only B1/B3 touched ----
    buf, size, pe = map_image(data)
    write_bytes(buf, 0x624F71 + 3, b"\x00")  # break the bus-token immediate
    before = ctypes.string_at(buf, size)
    r = PhysicsResult(); st = dll.ets2_hook_test_apply_physics(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    diffs = [i for i in range(size) if before[i] != after[i]]
    ok = (st == 2 and r.state == 2 and r.b1.state == 1 and
          r.b2.state == 3 and r.b3.state == 1 and
          0x624F82 not in diffs)
    print("\n[physics 3 missing B2] aggregate=%d (expect 2=PARTIAL) b1/b2/b3=%d/%d/%d %s"
          % (st, r.b1.state, r.b2.state, r.b3.state, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("physics 3 missing B2 failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 4: garbage image -> no writes ----
    junk = (ctypes.c_ubyte * 4096)()
    junk_before = bytes(junk)
    r = PhysicsResult()
    st = dll.ets2_hook_test_apply_physics(ctypes.cast(junk, ctypes.c_void_p), ctypes.byref(r))
    ok = (st == 3 and r.state == 3 and bytes(junk) == junk_before)
    print("\n[physics 4 garbage] state=%d (expect 3=NONE) %s"
          % (st, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("physics 4 garbage failed")

    print("\n===== SUMMARY:", "ALL PASS" if not failures else ("FAILURES: %r" % failures))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
