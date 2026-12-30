; COH2-Fixing - x64 MASM forwarding stubs for System32\version.dll
; Preserves all register and stack arguments for tail-jump forwarding.
; Stack alignment note:
;   On entry RSP = 16k + 8.
;   4 pushes (32B) + sub rsp, 28h (40B) = 72B => RSP = 16m + 0 before CALL.
;   32B shadow space is reserved for LoadRealVersionDll.

EXTERN LoadRealVersionDll:PROC

DEFINE_PROXY MACRO Name
    LOCAL fast_path, fail_path
EXTERN g_pfn_&Name:QWORD
PUBLIC Proxy_&Name

Proxy_&Name PROC
    mov rax, qword ptr [g_pfn_&Name]
    test rax, rax
    jnz fast_path

    push rcx
    push rdx
    push r8
    push r9
    sub rsp, 28h
    call LoadRealVersionDll
    add rsp, 28h
    pop r9
    pop r8
    pop rdx
    pop rcx

    mov rax, qword ptr [g_pfn_&Name]
    test rax, rax
    jz fail_path

fast_path:
    jmp rax

fail_path:
    xor eax, eax
    ret
Proxy_&Name ENDP
ENDM

.code

DEFINE_PROXY GetFileVersionInfoA
DEFINE_PROXY GetFileVersionInfoByHandle
DEFINE_PROXY GetFileVersionInfoExA
DEFINE_PROXY GetFileVersionInfoExW
DEFINE_PROXY GetFileVersionInfoSizeA
DEFINE_PROXY GetFileVersionInfoSizeExA
DEFINE_PROXY GetFileVersionInfoSizeExW
DEFINE_PROXY GetFileVersionInfoSizeW
DEFINE_PROXY GetFileVersionInfoW
DEFINE_PROXY VerFindFileA
DEFINE_PROXY VerFindFileW
DEFINE_PROXY VerInstallFileA
DEFINE_PROXY VerInstallFileW
DEFINE_PROXY VerLanguageNameA
DEFINE_PROXY VerLanguageNameW
DEFINE_PROXY VerQueryValueA
DEFINE_PROXY VerQueryValueW

END
