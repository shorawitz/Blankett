`fieldformat.*` and `fieldcalc.*` are copies of Kachet's reader
(github.com/shorawitz/kachet, `src/core/`). Keep them byte-for-byte in step with Kachet:
Blankett's tests parse every script Blankett writes with them, so what Blankett writes is
what Kachet reads. Change them in Kachet first, then copy them here.

`pagegeometry.*` is copied from Kachet too (mapping a page as shown to its PDF user space,
for /Rotate and the CropBox); keep it in step the same way.
