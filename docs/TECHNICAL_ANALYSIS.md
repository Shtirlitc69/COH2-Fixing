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

## Additional Engine Observations (Potential Future Work)

* **`SetThreadAffinityMask`** is invoked at RVA `0x00C91769` and `0x01703742` (plus `SetThreadIdealProcessor` at `0x014E5EF6`). Profiling thread placement on modern Intel hybrid (P/E-core) and AMD multi-CCD CPUs is a promising candidate for future releases.
* **Single-threaded DX11 rendering**: `SPDx11` uses `CreateDXGIFactory1` / `D3D11CreateDevice` / `CreateSwapChain` (`0x00CC025C`). Using DXVK can offload draw-call overhead on modern GPUs.
* **Sticky `Alt` key on Alt-Tab**: Left `Alt` is bound to camera rotation, and focus loss can leave the key state latched until `Alt` is tapped again.
* **Memory / `GetLogicalProcessorInformation`**: wrapper at `0x00AFAF50` counts logical/physical cores and caches.
