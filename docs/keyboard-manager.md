# Shared watch keyboard

The watch has a 410 × 502 portrait framebuffer, but the physical AMOLED
corners are rounded. Full-width keyboards anchored at the bottom used to
place their edge keys under the bezel.

All LVGL text/numeric keyboard instances now use `keyboard_manager.h`.
The individual screens still own their keyboard widgets and callbacks, so
a Wi-Fi password submission, message send or numeric field commit retains
its original behavior.

- `watch_keyboard_create(parent, profile)`: creates a hidden keyboard with
  shared geometry, compact key spacing and consistent legible font.
- `watch_keyboard_show(keyboard, textarea)`: binds the existing input field,
  brings the keyboard forward and temporarily moves/resizes the input field
  when it would be clipped or covered. It retains the textarea's password
  mode, maximum length and allowed characters.
- `watch_keyboard_hide(keyboard)`: hides the keyboard, detaches the field
  and restores its original size, alignment and stacking order.
- Screen unload restores any temporarily moved field. Deleting a field or
  keyboard also clears the associated manager session.

Profiles now share a 249-pixel height and up to 398-pixel width (6-pixel
side margins). The keyboard floats within its owning screen or smaller
dialog, independent of its scroll padding, with a 10-pixel bottom inset.
Five rows in QWERTY mode have approximately 45-pixel-high keys and a 22-pixel
font. The top row includes a double-width `1#` and common URL/reference
punctuation (`=` remains on the symbol keyboard). Case,
backspace, Enter, cursor motion, space, Hide (keyboard icon), and Done retain
their existing text-entry behavior. The final QWERTY row extends Hide and
Done into the curved side areas. The physical AMOLED and simulator display
mask clip the outer rectangular LVGL cells to the visible panel; the keyboard
hit test also rejects coordinates outside the modeled curve. No new drawing
layer, key widget or custom rendering buffer is needed. The middle Space key
is approximately 69 pixels wide (previously 53), and the outer icons remain
centered in the usable area. Key colors and pressed feedback are explicit.

`1#` opens the existing large four-row digit keypad. Its `#+=` control opens
the four-row printable ASCII punctuation layout (all 32 characters, with
`123` returning to digits). `ABC` returns to the previous letter case.
Signed/decimal numeric fields retain their own number-mode layout. Both
numeric modes use a 24-pixel font. The numeric and full-symbol keyboards
retain their narrower bottom rows with disabled corner spacers. The separate lock-screen PIN keypad is
unchanged. No new per-key widgets or task are required.

The desktop simulator masks the rounded corners and rejects new touch
contacts there. The radius (90 logical pixels) is an approximation, not a
measurement of the real AMOLED. Confirm margins on hardware before
tightening them.

The `rounded_keyboard_geometry` regression test opens the original
keyboard instances, checks every ordinary key rectangle against the mask
and verifies the curved outer keys' inner edges, centers and hit-test boundary,
checks active field visibility, and taps edge keys, modes, backspace,
confirmation, cancellation, common punctuation and cursor edits. It checks
that remaining corner spacers are disabled and taps in the reclaimed side
areas activate Hide and Done.
It also verifies that low input fields
return to their original positions after editing or screen navigation.
