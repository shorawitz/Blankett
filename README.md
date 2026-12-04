# Blankett

Make documents and fill-in forms on KDE Plasma, in the spirit of Scribus, without ever
mangling a PDF. Today Blankett adds fill-in fields to existing PDFs: text, check boxes,
radio buttons, drop-downs, lists and signature fields, with formats, checks, required
flags and calculations. Page layout (rulers, guides, precise placement, text, shapes and
images, new documents) is on the way: see the [roadmap](docs/ROADMAP.md). Free software
(GPL-3.0-or-later), built natively with Qt 6 and KDE Frameworks 6.

Its sibling [Kachet](https://github.com/shorawitz/kachet) fills in and signs PDFs; the
forms Blankett makes work in Kachet, Okular and Acrobat alike.

Named after *blankett*, Swedish for a printed form waiting to be filled in.

**Status:** early development. Open a PDF, draw fields on it or change the ones it has,
set their properties and save.

## Principles

- **The page stays the page.** Blankett adds to the PDF you already have and never draws
  its pages again, so the text, fonts, lines and images stay exactly as they were
  (`autotests/formwritertest.cpp` checks the page streams are unchanged). Programs that
  rebuild the pages on import, as Scribus does, mangle real forms.
- **Forms that work everywhere.** What Blankett writes is plain AcroForm with Acrobat's
  own form functions, so the fields, formats, checks and totals work in Acrobat, Okular
  and Kachet alike:
  - formats: numbers and money (`AFNumber_*`), percentages (`AFPercent_*`), dates
    (`AFDate_*`), times (`AFTime_*`), ZIP codes, phone and social security numbers, and
    masks (`AFSpecial_*`)
  - checks: number ranges (`AFRange_Validate`) and required fields
  - calculations: sum, product, average, minimum and maximum (`AFSimple_Calculate`), and
    simplified field notation (`Qty * Price + Shipping`), in the order you set (`/CO`)

  Each field is saved with its appearance drawn the way Acrobat lays it out (aligned,
  sized to fit, wrapped, one character per box), so it looks right before anyone types
  in it, upright on turned pages too.
- **A form's own fields, changed in place.** Fields a form already has open like new
  ones: move them, rename them, change their formats or calculations, or remove them.
  Saving writes only what changed, so whatever Blankett doesn't deal with (a field's
  look, rotation, extra actions, JavaScript of its own) stays as it was. A field's own
  JavaScript is never rewritten: its format and calculation are kept and shown as such.
  Fields Blankett can't edit yet (buttons, a field shown in more than one place, lists
  with separate export values) are shown in grey and left exactly as they are.
- **Renaming keeps totals adding up.** Renaming a field renames it in every calculation
  that uses it, sums and formulas alike, in one undo step. A formula keeps its spacing,
  and the new name is written as simplified field notation needs it (`Unit\ Qty`).
  Fields with JavaScript of their own, and grey ones, aren't rewritten; Blankett says so
  when they might still use the old name.
- **Nothing half done.** A field that can't be added (a name already taken, a page that
  isn't there, a calculation that can't be read) stops the save with a message, and the
  file is left as it was. Signed PDFs are refused, since adding fields would break their
  signatures.
- **KDE first.** KXmlGui menus, toolbars and shortcuts, Breeze icons, standard dialogs.

## How it works

| Piece | Library | Job |
|---|---|---|
| `src/core/formwriter` | qpdf | Adds new fields (widget annotations, appearances, the form's fonts `/Helv` and `/ZaDb`), changes the form's own fields in place key by key, removes and renames them, and keeps the calculation order (`/CO`) |
| `src/core/formreader` | qpdf | Reads a form's own fields back as editable fields (or locked, with the reason), each remembering where it came from |
| `src/core/textappearance`, `fontmetrics` | — | Draws text and list fields' appearances (alignment, automatic size, wrapping, comb, password, border and background), measuring the field's own font or a standard one; qpdf draws fonts it can't measure |
| `src/core/fieldrename` | — | A renamed field in the calculations that use it, read the way Kachet's reader reads them |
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

What Poppler says while drawing pages (fonts a PDF doesn't embed, and so on) is hidden;
`QT_LOGGING_RULES="blankett.poppler.debug=true"` shows it. Run from `build/`, the desktop
portal says it can't find the app's ID: `cmake --install build` puts the desktop file in
place.

## Using it

1. **File > Open** a PDF: a printed form, or one with fields already, which you can
   change like new ones. The **Pages** panel on the left (F9) shows every page with its
   fields; click one to go there.
2. Pick a kind of field in the toolbar, then drag a box on the page, or click for the
   usual size. Drag a field to move it, its corner to resize it; arrow keys nudge it
   (Shift for 10 points).
3. Set the selected field's properties on the right: name, tooltip, required, a border
   and background colour (none unless you ask: a printed form has its own lines), and by kind
   its format (money, dates, ZIP codes…), range, calculation (a sum of fields, or a
   formula such as `Qty * Price`), list items, or value when ticked. Radio buttons with
   the same name are one group. A field that gets a calculation is locked (read-only), so
   the result can't be typed over; untick **Lock the result** to allow it.
4. **Edit > Duplicate** (Ctrl+Shift+D) copies the selected fields just below themselves
   (Ctrl+click to select several). Names count on (`Qty 1` → `Qty 2`), and a calculation
   among the copied fields works on the copies: duplicate a row whose subtotal is
   `Qty 1 * Price 1` and the new row's is `Qty 2 * Price 2`. Move the copies to the next
   line and duplicate them again: the next copies go as far again. **Copy**, **Cut** and
   **Paste** do the same across pages, and into another PDF opened after copying; paste
   goes on the page you're looking at. A radio button copied on its own is another choice of its group; a whole
   group copied is a new group.
5. **Edit > Calculation Order…** (or **Change…** next to a calculated field's place)
   sets the order calculated fields are worked out in: a total goes after the subtotals
   it adds up. A form's own order is kept, and grey fields keep their places in it.
6. **Save** writes a copy (`form-form.pdf` for `form.pdf`) unless you choose otherwise;
   saving again writes the opened file plus the fields, never the fields twice.

## Known limits

- Push buttons, a field shown in more than one place, and lists whose items have separate
  export values are shown in grey and kept as they are, not edited.
- A field's own JavaScript (a format or calculation Blankett doesn't read) isn't
  copied with it; Blankett says so when you copy one.
- Signed and encrypted PDFs are refused: changing them would break the signatures, or
  needs the password.
- Blankett draws field text in the standard fonts and in a form's own simple fonts. Text
  in a form's own composite (Type 0) fonts is drawn by qpdf instead, which doesn't align
  it. Characters outside Windows-1252 show as “?” until the field is filled in.
- On a turned page, Poppler (Okular, Kachet) draws a list box sideways once an item is
  chosen there. Blankett's own drawing is upright, and text fields and drop-downs stay
  upright when filled.
- What Blankett writes is checked by reading it back with Poppler, as Okular and Kachet
  do, and with Kachet's own reader. It hasn't yet been checked in Acrobat.
