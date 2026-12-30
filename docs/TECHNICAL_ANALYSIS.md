# Technical Analysis — RelicCoH2.exe (v4.0.24336.0, x64)

- **Target binary**: `RelicCoH2.exe` (x64 PE32+, `ImageBase = 0x140000000`, FileVersion `4.0.24336.0`)
- **Integrity / Signing**: Authenticode signed (`SECURITY` directory at file offset `0x3268E00`, size `9176` bytes).
- **On-disk self-CRC**: At RVA `0x007A68D0..0x007A68F3`, the game calls `CalculateFileCrc` (`0x004BD8B0`) on `RelicCoH2.exe` on disk. For this reason, **patching the executable on disk is avoided** in favor of a `version.dll` proxy loaded at runtime (note: `version.dll` is not in Windows `KnownDLLs`).

---

## Bug 1: Missing Windows Language Bar & Broken Layout Switching

### Location
Keyboard initialization function: RVA `0x00B00E10..0x00B016B1`.

### Disassembly Summary
1. `0x00B014B2`: loads string `"00000409"` (US English).
2. `0x00B014B9`: calls `USER32.dll!LoadKeyboardLayoutA("00000409", 0x80 /* KLF_NOTELLSHELL */)`.
3. `0x00B014CD`: calls `USER32.dll!GetKeyboardLayout(0)` to get the active thread layout.
4. `0x00B014F0..0x00B015A1`: builds key remapping table via `MapVirtualKeyExA`.
5. `0x00B015A3..0x00B015A6`: **unconditionally** calls `USER32.dll!UnloadKeyboardLayout(usLayout)`.

```asm
0x00b014b2: lea  rcx, [rip + 0x1472d6f]   ; "00000409"
0x00b014b9: call qword ptr [rip + 0x13afdc1] ; USER32.dll!LoadKeyboardLayoutA
0x00b014bf: mov  r14, rax
...
0x00b015a3: mov  rcx, r14
0x00b015a6: call qword ptr [rip + 0x13afccc] ; USER32.dll!UnloadKeyboardLayout
```

### Root Cause
Windows refuses to unload the **currently active** keyboard layout, so players whose primary layout is US English never notice this bug. When the primary active layout is non-English (e.g., Russian), `UnloadKeyboardLayout(0x04090409)` succeeds and removes US English from the Windows session entirely. With only one layout left, Windows hides the language indicator and disables `Alt+Shift` / `Win+Space`.

### Fix in COH2-Fixing
* IAT-hook `USER32.dll!LoadKeyboardLayoutA` and `USER32.dll!UnloadKeyboardLayout`.
* Snapshot `GetKeyboardLayoutList` at DLL initialization and immediately before each `LoadKeyboardLayoutA` call.
* Block `UnloadKeyboardLayout(hkl)` (return `TRUE`) if `hkl` existed prior to the game loading it; allow unloading genuinely temporary layouts.

---

## Bug 2: Network Speed-Up / Slow-Down Oscillations After Alt-Tab

### Mechanism A: Fullscreen Reset & Occlusion (`Dx11Device::WndProc`)
* RVA `0x00CC8F9D..0x00CC8FD4`: on focus loss in exclusive fullscreen, the engine calls `IDXGISwapChain::SetFullscreenState(FALSE, nullptr)` and `ShowWindow(hWnd, SW_MINIMIZE)`.
* `Dx11Device::SwapBuffers` (`0x00CC286A`) checks for `DXGI_STATUS_OCCLUDED` (`0x087A0001`) and clears `m_bCanRender` (`+0x158`).
* Mitigation without patching: Steam launch flags `-window -fullwindow -lockMouse` (verified in binary at `0x008049CB` and `0x00B015B3`; note `-forceactive` does **not** exist in `RelicCoH2.exe`).

### Mechanism B: Hardcoded `Sleep(50)` in Main Loop
* Main loop function: RVA `0x004BDE50..0x004BE452`.
* RVA `0x004BE402..0x004BE416`:

```asm
0x004be402: cmp  byte ptr [rdi + 0x590], 0  ; bCanRender
0x004be409: jne  0x1404be41b
0x004be40b: cmp  byte ptr [rdi + 0x10], 0   ; simulation stepped flag
0x004be40f: jne  0x1404be41b
0x004be411: mov  ecx, 0x32                  ; 50 ms
0x004be416: call 0x140afc490                ; jmp [KERNEL32.dll!Sleep]
```

* Unique `.text` pattern (1 match):
  `80 BF 90 05 00 00 00 75 10 80 7F 10 00 75 0A B9 32 00 00 00 E8`
  Immediate `0x32` at offset `+0x10` (RVA `0x004BE412`).
* `SimulationController::Step` (`0x00834D10..0x00834F24`) advances at most 1 simulation tick per loop iteration. Combined with Windows 10/11 background timer coarsening, `Sleep(50)` pushes tick processing well below the required cadence.

### Mechanism C: Adaptive Network Queue Pacer (`NetPeriod`)
* `NetPeriod::Ctor`: RVA `0x00D466E0..0x00D46A4F`.
* `NetPeriod::Update`: RVA `0x00D46AC0..0x00D46D2B`.
* Default parameters (`0x00D467FF..0x00D46814` and `0x00D469F1..0x00D46A2A`):
  * `+0x58`: `40` (`0x28`)
  * `+0x5C`: `2` s (`PACKET_QUEUE_INCREASE_TIME`)
  * `+0x60`: `10` s (`PACKET_QUEUE_DECREASE_TIME`)
  * `+0x64`: `2` (min target queue)
  * `+0x68`: `12` (max target queue)
  * `+0x70`: `1.25f` (`0x3FA00000`, slow-down cap)
  * `+0x74`: `0.80f` (`0x3F4CCCCD`, fast-forward cap)
* Unique `.text` pattern for queue times (1 match):
  `C7 43 58 28 00 00 00 C7 43 5C 02 00 00 00 C7 43 60 0A 00 00 00`
  Immediate `0x0A` at offset `+0x11` (RVA `0x00D46810`).

### Fix in COH2-Fixing
1. Patch `Sleep(50)` -> `Sleep(5)` (configurable `1..50`).
2. Patch `PACKET_QUEUE_DECREASE_TIME` `10` s -> `4` s (configurable `2..30`).
3. Call `SetProcessInformation(ProcessPowerThrottling)` to disable `EXECUTION_SPEED` and `IGNORE_TIMER_RESOLUTION` throttling (with fallback to `EXECUTION_SPEED` only on older Windows 10 builds).
4. Call `timeBeginPeriod(1)` (cleaned up via `timeEndPeriod(1)` on detach) and optionally raise process priority to `ABOVE_NORMAL`.

---

## Bug 3: Sticky `Alt` Key After Alt-Tab *(v1.1.0)*

* CoH2's `ResyncPressedKeys` (RVA `0x00B02BD6..0x00B02CA4`) iterates virtual keys `0..255` and calls `USER32.dll!GetAsyncKeyState` on focus changes.
* When returning via `Alt+Tab`, `Alt` is often still physically down or released out-of-band, leaving camera rotation latched.
* **Fix**: IAT-hook `CreateWindowExA` / `CreateWindowExW` to subclass the `Plat::Window` top-level window (auto-detecting `IsWindowUnicode`), send synthetic `WM_KEYUP` / `WM_SYSKEYUP` for `VK_MENU` (`lParam = 0xC0380001`) on `WM_KILLFOCUS` / `WA_INACTIVE`, and suppress `GetAsyncKeyState(VK_MENU / VK_LMENU / VK_RMENU)` during `WM_SETFOCUS` / `WM_ACTIVATE` handling.

---

## Hidden Engine Command-Line Flags *(v1.1.0, fixed in v1.1.1)*

`RelicCoH2.exe`'s CRT entry (`WinMainCRTStartup`, entry `0x01B75098`) calls `api-ms-win-crt-runtime-l1-1-0.dll!_get_narrow_winmain_command_line` (IAT RVA `0x01EB1B60`, call at `0x01B789D4`) to supply `WinMain`'s `lpCmdLine` (which feeds `RUN-OPTIONS` and flag parsing via `HasCommandLineFlag` at `0x00AF8280` / `GetCommandLineInt` at `0x00AF8640`). Hooking `_get_narrow_winmain_command_line` (alongside `GetCommandLineW` at `0x00AF9939` and `GetCommandLineA`) ensures all `[Graphics]` overrides are reliably injected:
* `-noreflections` (`0x00DD18F4`)
* `-shadowSize <N>` (`0x00BBDDB5`) / `-cubeShadowSize <N>` (`0x00BBDDD9`)
* `-noshadows` (`0x00BBDCD9`)
* `-nodisplacement` (`0x009A0FCF`)
* `-disableAlienFX` (`0x00AF2F80`)
* `-oldRainSplashes` (`0x00B80E1E`)

---

## Hardcoded 8-Thread Cap in `GetMaxThreads` *(v1.1.0)*

* Function at RVA `0x00AFB2F0..0x00AFB33A` reads logical cores and `-maxthreads`, then clamps the result to `[2, 8]`:

```asm
0x00afb316: cmp   eax, ebx
0x00afb318: cmovg eax, ebx
0x00afb31b: cmp   eax, 8
0x00afb31e: jle   0x140afb32b
0x00afb320: mov   eax, 8
0x00afb325: add   rsp, 0x20
0x00afb329: pop   rbx
0x00afb32a: ret
```

* Unique `.text` pattern (1 match at RVA `0x00AFB316`):
  `3B C3 0F 4F C3 83 F8 08 7E 0B B8 08 00 00 00 48 83 C4 20 5B C3`
* Setting `MaxThreads=9..64` in `coh2_fixing.ini` updates both immediates (`+0x07` and `+0x0B`).

---

## Measured DXVK Note (GPU-Bound Hardware)

Tested on *AMD Ryzen 5 3550H (4C/8T) + NVIDIA GeForce GTX 1050 (3 GB, driver 582.66, Vulkan 1.4.312)* with `DXVK v3.2.1` (x64):
* Native DX11: Run 1 `28.38 / 40.38 / 58.94`, Run 2 `1.77 / 38.23 / 60.10`
* DXVK v3.2.1: Run 1 `27.32 / 35.84 / 58.13`, Run 2 `1.71 / 34.88 / 59.06`
* DXVK fell back to `Binding model: Legacy` on Pascal and spoofed AMD vendor ID (`0x1002`), causing a ~4–5 FPS regression on GPU-bound NVIDIA hardware.
* Also note: launching with `-notriplebuffer` + VSync ON on a 60 Hz display causes hard 60 ↔ 30 FPS step-downs whenever frame time exceeds 16.67 ms.
