# Debug report: "Waiting for frames" (Europa, Final Fantasy VII Rebirth; earlier: Onimusha)

Method: gstack `investigate` (no fix without a root cause: investigate, analyse, state a testable hypothesis, verify,
then fix with a regression test).

## Symptom
Hooks install, the CPU fix works, the overlay stays on "Waiting for frames...". Exactly one Present call reaches the
plugin, then none. The user reports it works when a third-party `dxgi.dll` (ReShade / OptiScaler) is present.

## Evidence from the logs
* One Present call seen (at about 1 s), zero afterwards, in every failing run.
* The integrity check reports "RESTORED to its original bytes" for exactly the functions that had been CALLED
  (Europa: `Present`; FF7 Rebirth: `Present1` and `CreateSwapChain`). Functions never called stayed intact.
* The check runs every 2 s, so the 2.4-2.6 s timestamps are when it was NOTICED, not when it happened.
* `RTSSHooks64.dll` (RivaTuner) is loaded in both games. It is also loaded in a game where frames ARE counted
  (Cyberpunk), but there the hooked `Present` belonged to another module, not to Windows' `dxgi.dll`.

## Root cause (mechanism: reproduced; culprit: not proven)
Another hooker patched the function before the plugin did, in "restore my saved bytes, call, re-write my jump" style.
The plugin patches on top of that jump. On the first call the other tool re-writes ITS jump and the plugin's is gone;
the plugin had recorded that jump as the "original", hence the message.

`make repro` shows this with the real, unmodified MinHook library (Linux x86-64, with a small Win32 shim):
1 frame counted out of 100 calls and "RESTORED" for the called function, "intact" for the uncalled one. Controls
(no other hooker; other hooker installed after ours) count 100. This matches both field signatures.

With a third-party `dxgi.dll` the plugin hooks THAT module's function, which the other hooker does not touch, which
is consistent with the report that it works then.

Not proven: WHICH tool does it on the affected PC. RivaTuner is the suspect. 1.9.2 logs, before hooking, whether each
function is already patched and which module that patch leads into.

## Fix
A second interception that does not depend on code bytes: the swap chain's method-table (vtable) entries for
`Present` / `Present1` are patched as well (added in 1.9.1, before this investigation; the reproduction confirms it
counts 100 of 100 in the failing arrangement). Regression tests: `make repro`, `tests/test_vtable_patch.cpp`.

## Status: DONE_WITH_CONCERNS
* Not run on Windows. The reproduction models the other hooker; it is not RivaTuner itself.
* The method-table layer covers Direct3D 10/11/12 (DXGI) only. Direct3D 8/9, OpenGL and Vulkan hooks could be undone
  the same way.
