# Phoenix editor interaction checks

## Automated pass

From the repository root, follow the [desktop build prerequisites](../../../docs/building.md), install Pillow in your Python environment, then run

```powershell
cmake -S . -B build -DPHOENIX_INTERACTION_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Phoenix phoenix_tests --parallel 6
python tools/qa_check.py
```

The runner stops on the first failed suite. It runs the offscreen interaction tests, unit and round-trip tests, drawing checks and authoring checks. For a quick rerun of the interaction tests alone, use `ctest --test-dir build -C Release -R phoenix_interactions --output-on-failure`. The Tests workflow enables this CMake option. It defaults to off in fresh builds. Use a separate build directory or turn the option off before packaging a release.

The interaction tests send keys to the focused Qt widget in a real editor window. They exercise text and numeric edits, playback, layer toggles and parenting, X-sheet and timeline commands, symbol scope, undo and redo, document tabs, workspaces and a saved hierarchy. They use temporary settings and a copy of the fixture. The layer drop uses synthetic Qt drag events. Repeat the pointer checks below on the target OS to cover native drag initiation.

### Local browser check

With the web toolchain and Python Playwright installed, build both editions and include the browser check in the same run. This example uses installed Chrome. For Playwright's bundled browser, run `python -m playwright install chromium` and omit `--channel chrome`.

```powershell
python tools/web/build_web.py --with-studio
python tools/qa_check.py --web build-wasm32/webeditor --channel chrome
```

The browser check serves Phoenix and Phoenix Studio on loopback. It renames Front to `b.o`, verifies a single undo returns to the clean state, redoes the rename and deletes both squares. A temporary host receives the saved project. Desktop Phoenix checks the saved layer names and renders frames 1 and 9. This uses no Cloud account or live storage. A browser failure leaves a screenshot in `build/`.

### Immediate host save after rename

The web pass checks two timings. The first waits for the rename to reach undo history. The second calls Save immediately after Enter. This catches a regression where the saved file contained `Front` while the layer list showed `b.o`. The desktop test also checks the saved file before another user action can finish the rename. To run the second browser check on its own, use

```powershell
python tools/qa_check.py --web build-wasm32/webeditor --channel chrome --immediate-save
```

This stress check deletes the artwork first, undoes and redoes the deletion, renames Front, then calls the host's `_phoenix_save()` as soon as Enter returns. It fails if the saved layer list contains the old name. A single passing run can miss the timing window. Also check Ctrl+S with a physical keyboard before a release.

## Manual pass

Open a copy of [DOMDocument.xml](DOMDocument.xml) with the default shortcuts and the timeline visible. Frame numbers here start at 1. The document lasts 20 frames. Front is the left square, Back the right square. Both change from red to blue at frame 9. Only Back grows. Guide and Bottom are empty, adjacent layers at the root.

Reopen the original between groups or undo each change. Record the build, OS, display scale, input device, exact gesture, focused control, expected result and actual result. Check which layer and frame changed even if the stage looks right.

### Before a release

| Check | Steps | Expected result |
| --- | --- | --- |
| Rename and play | Double-click Front's name. Replace it with `b.o`. Try Escape, Return and keypad Enter on separate attempts. Undo a committed rename. Then focus an empty part of the stage and press Return twice. | Escape cancels. Both Enter keys commit once. Typing neither changes tools nor steps the playhead. Undo restores Front. Only the stage starts and stops playback. |
| Numeric focus | Click stage zoom, enter 75 and press Return. Without clicking elsewhere press F2. Type 80 and press Escape. Then focus the stage and press F2. | The first F2 edits the number. Escape leaves 75%. The second F2 toggles Output. |
| Layer hierarchy | Drag Bottom by its name onto the **middle** of Guide immediately above. Undo, redo and save a copy. Reopen the copy. Repeat with a folder and a mask in fresh documents. | The layer becomes a child even though its position in the list need not change. Undo restores siblings, redo restores the relationship, and reopening preserves it. |
| Layer toggles | Drag from Front to Bottom in the eye column. Try slowly, then quickly, resetting after each pass. Repeat with the padlock and in reverse. | All four rows take the state of the first row, including intermediate rows. The other column stays unchanged. |
| X-sheet targeting | Open Window > X-Sheet. Click Back at frame 2 and press F6. Undo. Click Front at frame 2, press Right, then F6. Undo. Repeat with X instead of F6. | Both paths target Back at frame 2. The timeline highlights Back. F6 inserts a key and X exposes a blank. Front stays untouched. |
| X-sheet drawings | At frame 5 in Back type 2 and press Return. Inspect frame 5, then undo. Repeat on Front. | A new key shows the blue drawing on each layer. Front stays the same size. Back grows. Delete on that new key restores the previous hold. |
| Pending edits | In Front at frame 2 type 1, Escape, then Return. Repeat with Down or Right instead of Escape. Compare with clicking frame 3 after typing. | Escape, arrow navigation and clicking another cell discard pending digits. Return advances one row without creating a key. |

### Rotate additional checks between passes

- **Stage and text.** With Text active, type letters that normally select tools, punctuation and a newline. Select a substring and use copy, paste and undo. Leave text editing and verify the same shortcuts operate on stage objects again.
- **Timeline and symbols.** Insert a key in a held span, move it, undo and redo. Edit a symbol in place on a later frame, then exit. Check the parent frame, selection and surrounding artwork.
- **Tools and transforms.** On a rotated drawing, drag a point or transform handle. Press Escape mid-drag, then release. Compare with a completed drag followed by one undo. Check that the next click starts a new gesture.
- **Panels and documents.** Leave an edit in progress, switch tabs, and return. Check that only the original document can be changed by the pending edit. Repeat while a second window is open.
- **Persistence.** Save a copy, reopen it and export frames 1 and 9. Compare colors, size, hierarchy and frame counts with the editor. Check the same scene in the browser editor where supported.
