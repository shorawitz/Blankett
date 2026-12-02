# Blankett

Add fill-in fields to existing PDFs on KDE Plasma: text, check boxes, radio buttons,
drop-downs, lists and signature fields, with formats, checks, required flags and
calculations. Free software (GPL-3.0-or-later), built natively with Qt 6 and KDE
Frameworks 6. The form designer to go with [Kachet](https://github.com/shorawitz/kachet),
which fills the forms in.

Named after *blankett*, Swedish for a printed form waiting to be filled in.

**Status:** early development. Open a PDF, draw fields on it, set their properties and
save; changing the fields a form already has comes next.

## Principles

- **The page stays the page.** Blankett adds fields on top of the PDF you already have.
  It never draws the pages again, so the text, fonts, lines and images stay exactly as
  they were (`autotests/formwritertest.cpp` checks the page streams are unchanged).
  Programs that rebuild the pages on import, as Scribus does, mangle real forms.
- **Forms that work everywhere.** What Blankett writes is plain AcroForm with Acrobat's
  own form functions, so the fields, formats, checks and totals work in Acrobat, Okular
  and Kachet alike:
  - formats: numbers and money (`AFNumber_*`), percentages (`AFPercent_*`), dates
    (`AFDate_*`), times (`AFTime_*`), ZIP codes, phone and social security numbers, and
    masks (`AFSpecial_*`)
  - checks: number ranges (`AFRange_Validate`) and required fields
  - calculations: sum, product, average, minimum and maximum (`AFSimple_Calculate`), and
    simplified field notation (`Qty * Price + Shipping`), in the order you set (`/CO`)
- **Nothing half done.** A field that can't be added (a name already taken, a page that
  isn't there, a calculation that can't be read) stops the save with a message, and the
  file is left as it was. Signed PDFs are refused, since adding fields would break their
  signatures.
- **KDE first.** KXmlGui menus, toolbars and shortcuts, Breeze icons, standard dialogs.

## How it works

| Piece | Library | Job |
|---|---|---|
| `src/core/formwriter` | qpdf | Adds the fields, their widget annotations and appearances, the form's fonts (`/Helv`, `/ZaDb`) and calculation order to the existing file |
| `src/core/fieldscripts` | — | Writes the format, keystroke, validate and calculate JavaScript the way Acrobat does |
| `src/core/fieldformat`, `fieldcalc` | — | Kachet's reader, copied as is: the tests read back everything Blankett writes with it |
| `src/core/fieldspec.h` | — | One field as designed |
| `src/ui/pageview` | Poppler-Qt6 | Draws the pages; the fields being designed are items on top, in points on the page as shown |
| `src/ui/propertiespanel` | — | The selected field's name, flags, format, checks, calculation, items or value |
| `src/ui/mainwindow` | KXmlGui | Menus, the field tools, undo, and Save, which maps each box to the page's own coordinates (`/Rotate`, CropBox) and hands the fields to `formwriter` |

## Build

```bash
scripts/install-deps.sh          # once, needs sudo
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build   # tests (always off-screen)
./build/bin/blankett [file.pdf]
```

## Using it

1. **File > Open** a PDF: a printed form, or one with fields already (they show in grey,
   and new fields go alongside them).
2. Pick a kind of field in the toolbar, then drag a box on the page, or click for the
   usual size. Drag a field to move it, its corner to resize it; arrow keys nudge it
   (Shift for 10 points).
3. Set the selected field's properties on the right: name, tooltip, required, and by kind
   its format (money, dates, ZIP codes…), range, calculation (a sum of fields, or a
   formula such as `Qty * Price`), list items, or value when ticked. Radio buttons with
   the same name are one group.
4. **Save** writes a copy (`form-form.pdf` for `form.pdf`) unless you choose otherwise;
   saving again writes the opened file plus the fields, never the fields twice.
