#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Offline validation of ets2_coach_hook_test.dll.

The test maps eurotrucks2.exe into a private VirtualAlloc buffer with the
normal PE section layout, then calls the *production* scanner/patcher code
through the test export.  This exercises the exact code that runs inside the
game, without starting the game.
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
DLL = os.path.join(ROOT, "build", "ets2_coach_hook_test.dll")

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.VirtualAlloc.restype = ctypes.c_void_p
k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32]
k32.VirtualFree.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32]
k32.RtlMoveMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]

MEM_COMMIT = 0x1000
MEM_RESERVE = 0x2000
MEM_RELEASE = 0x8000
PAGE_READWRITE = 0x04

if not os.path.exists(EXE):
    print("eurotrucks2.exe not found at:", EXE)
    print("Copy the game's eurotrucks2.exe into the repository root to run this")
    print("offline test. The file is ignored by git and must not be committed.")
    sys.exit(2)

if not os.path.exists(DLL):
    print("test DLL not found at:", DLL)
    print("Run build.ps1 first to produce build/ets2_coach_hook_test.dll.")
    sys.exit(2)


class HookResult(ctypes.Structure):
    _fields_ = [
        ("state", ctypes.c_uint32),
        ("mode", ctypes.c_uint32),
        ("image_base", ctypes.c_uint64),
        ("image_size", ctypes.c_uint32),
        ("timestamp", ctypes.c_uint32),
        ("string_rva", ctypes.c_uint32),
        ("fade_rva", ctypes.c_uint32),
        ("lea_rva", ctypes.c_uint32),
        ("cmp_rva", ctypes.c_uint32),
        ("branch_rva", ctypes.c_uint32),
        ("branch_len", ctypes.c_uint32),
        ("struct_disp", ctypes.c_int32),
        ("je_target_rva", ctypes.c_uint32),
        ("orig_byte", ctypes.c_uint32),
        ("new_byte", ctypes.c_uint32),
        ("exact_hits", ctypes.c_uint32),
        ("refs", ctypes.c_uint32),
    ]


def map_image(data):
    pe = pefile.PE(data=data, fast_load=True)
    size = pe.OPTIONAL_HEADER.SizeOfImage
    buf = k32.VirtualAlloc(None, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
    if not buf:
        raise OSError("VirtualAlloc failed")
    ctypes.memset(buf, 0, size)
    hdr = min(pe.OPTIONAL_HEADER.SizeOfHeaders, len(data))
    ctypes.memmove(buf, data, hdr)
    for s in pe.sections:
        raw = data[s.PointerToRawData:s.PointerToRawData + s.SizeOfRawData]
        if raw:
            ctypes.memmove(buf + s.VirtualAddress, raw, len(raw))
    return buf, size, pe


def read_bytes(addr, rva, n):
    return ctypes.string_at(addr + rva, n)


def write_bytes(addr, rva, blob):
    ctypes.memmove(addr + rva, blob, len(blob))


def main():
    print("exe:", EXE)
    print("sha256:", hashlib.sha256(open(EXE, "rb").read()).hexdigest())
    dll = ctypes.WinDLL(DLL)
    dll.ets2_hook_test_apply.restype = ctypes.c_uint32
    dll.ets2_hook_test_apply.argtypes = [ctypes.c_void_p, ctypes.POINTER(HookResult)]
    struct_size = dll.ets2_hook_test_struct_size()
    print("hook_result size: dll=%d python=%d" % (struct_size, ctypes.sizeof(HookResult)))
    assert struct_size == ctypes.sizeof(HookResult)

    data = open(EXE, "rb").read()
    failures = []

    # ---- test 1: pristine image gets patched ----
    buf, size, pe = map_image(data)
    before = ctypes.string_at(buf, size)
    r = HookResult()
    st = dll.ets2_hook_test_apply(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    print("\n[test1 pristine] state=%d mode=%d" % (r.state, r.mode))
    for name in ("image_size", "timestamp", "string_rva", "fade_rva", "lea_rva", "cmp_rva",
                 "branch_rva", "branch_len", "struct_disp", "je_target_rva",
                 "orig_byte", "new_byte", "exact_hits", "refs"):
        print("   %-14s %s" % (name, hex(getattr(r, name))))
    ok = True
    expect = {
        "state": 1, "mode": 1, "timestamp": 1794571567, "string_rva": 0x22B57D8,
        "fade_rva": 0x22B57F8,
        "lea_rva": 0x5AC0C1, "cmp_rva": 0x5AC0B8, "branch_rva": 0x5AC0BF,
        "branch_len": 2, "struct_disp": 0x470, "je_target_rva": 0x5AC0E8,
        "orig_byte": 0x74, "new_byte": 0xEB, "exact_hits": 1, "refs": 1,
    }
    for k, v in expect.items():
        if getattr(r, k) != v:
            ok = False
            failures.append("test1 %s = %s, expected %s" % (k, hex(getattr(r, k)), hex(v)))
    branch_before = before[r.branch_rva:r.branch_rva + 2]
    branch_after = after[r.branch_rva:r.branch_rva + 2]
    print("   branch before:", branch_before.hex(), "after:", branch_after.hex())
    if branch_before != b"\x74\x27" or branch_after != b"\xeb\x27":
        ok = False
        failures.append("test1 branch bytes wrong")
    diffs = [i for i in range(size) if before[i] != after[i]]
    print("   diff bytes:", [hex(x) for x in diffs])
    if diffs != [r.branch_rva]:
        ok = False
        failures.append("test1 patch touched more than one byte")
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    ins = list(md.disasm(after[r.branch_rva:r.branch_rva + 2], 0x140000000 + r.branch_rva))
    print("   disasm:", ["%s %s" % (i.mnemonic, i.op_str) for i in ins])
    if not ins or ins[0].mnemonic != "jmp":
        ok = False
        failures.append("test1 patched instruction is not jmp")
    print("   PASS" if ok else "   FAIL")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 2: idempotent second run ----
    buf, size, pe = map_image(data)
    before = ctypes.string_at(buf, size)
    r1 = HookResult(); dll.ets2_hook_test_apply(buf, ctypes.byref(r1))
    mid = ctypes.string_at(buf, size)
    r2 = HookResult(); st2 = dll.ets2_hook_test_apply(buf, ctypes.byref(r2))
    after = ctypes.string_at(buf, size)
    diffs = [i for i in range(size) if before[i] != after[i]]
    ok = (r1.state == 1 and st2 == 2 and mid == after and
          after[r2.branch_rva] == 0xEB and diffs == [r1.branch_rva])
    print("\n[test2 idempotent] state=%d (expect 2) stable=%s diffs=%s %s"
          % (r2.state, mid == after, [hex(x) for x in diffs], "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test2 idempotent failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 3: pre-patched image (disk patch) ----
    buf, size, pe = map_image(data)
    write_bytes(buf, 0x5AC0BF, b"\xEB")
    r = HookResult(); st = dll.ets2_hook_test_apply(buf, ctypes.byref(r))
    ok = (st == 2 and r.orig_byte == 0xEB)
    print("\n[test3 pre-patched] state=%d orig=0x%X (expect 2/0xEB) %s"
          % (r.state, r.orig_byte, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test3 pre-patched failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 4: missing string -> no writes ----
    buf, size, pe = map_image(data)
    write_bytes(buf, 0x22B57D8 + 3, b"X")
    before = ctypes.string_at(buf, size)
    r = HookResult(); st = dll.ets2_hook_test_apply(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    ok = (st == 3 and after == before)
    print("\n[test4 missing string] state=%d (expect 3) unchanged=%s %s"
          % (r.state, after == before, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test4 missing string failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 5: broken failure block -> no writes ----
    buf, size, pe = map_image(data)
    write_bytes(buf, 0x5AC0E3, b"\x90\x90\x90\x90\x90")  # destroy the call
    before = ctypes.string_at(buf, size)
    r = HookResult(); st = dll.ets2_hook_test_apply(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    ok = (st == 4 and after == before)
    print("\n[test5 broken block] state=%d (expect 4) unchanged=%s %s"
          % (r.state, after == before, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test5 broken block failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 5b: unknown displacement -> semantic fallback still patches ----
    buf, size, pe = map_image(data)
    write_bytes(buf, 0x5AC0B8 + 2, b"\x78\x04\x00\x00")  # cmp [rcx+0x478],0
    r = HookResult(); st = dll.ets2_hook_test_apply(buf, ctypes.byref(r))
    after = ctypes.string_at(buf, size)
    ok = (st == 1 and r.mode == 2 and r.struct_disp == 0x478 and
          after[0x5AC0BF] == 0xEB)
    print("\n[test5b semantic fallback] state=%d mode=%d disp=0x%X (expect 1/2/0x478) %s"
          % (r.state, r.mode, r.struct_disp, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test5b semantic fallback failed")
    k32.VirtualFree(buf, 0, MEM_RELEASE)

    # ---- test 6: garbage buffer -> BAD_IMAGE, no writes ----
    junk = (ctypes.c_ubyte * 4096)()
    junk_before = bytes(junk)
    r = HookResult(); st = dll.ets2_hook_test_apply(ctypes.cast(junk, ctypes.c_void_p), ctypes.byref(r))
    ok = (st == 6 and bytes(junk) == junk_before)
    print("\n[test6 garbage] state=%d (expect 6) %s" % (r.state, "PASS" if ok else "FAIL"))
    if not ok:
        failures.append("test6 garbage failed")

    print("\n===== SUMMARY:", "ALL PASS" if not failures else ("FAILURES: %r" % failures))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
