# Blankett: rules for agents

Blankett is a KDE page-layout and form designer in the spirit of **Scribus**: make
documents and fill-in forms, place things precisely, edit each object's properties.
Unlike Scribus, it **never mangles a PDF**. Scribus rebuilds a PDF's pages when it imports
one, which wrecks real forms; Blankett keeps everything a PDF already has, exactly.
The plan is in `docs/ROADMAP.md`.

## Direction

- **Scribus is the model for the app**: layout (rulers, properties, outline, layers),
  precise placement (units, X/Y/W/H, grid, guides, snapping, align and distribute),
  tabbed object and field dialogs, and making documents, not only fields. When unsure how
  something should look or work, look at what Scribus does, then do it the KDE way.
- **Kachet (github.com/shorawitz/kachet) is a sibling, not the model.** It fills in and
  signs PDFs: a different job for a different person. Kachet is the reference only for
  (a) what readers parse (`fieldformat`, `fieldcalc`), (b) adding to a PDF without
  re-rendering it, and (c) code conventions. Don't copy Kachet's UI patterns into
  Blankett without asking. The two apps never give one shortcut two jobs (Ctrl+D is
  Kachet's Add Today's Date).

## Never break these

- **Never rewrite, re-render or drop what a PDF already has.** Its page `/Contents`
  streams, fonts, XObjects and images stay byte for byte. What Blankett adds (fields,
  widget annotations, and page content once the roadmap gets there) is added as new
  objects alongside: new content goes in new streams appended to a page's `/Contents`
  with resources of its own, recorded so Blankett can edit or remove only what it added.
  `formwritertest::pagesUntouched` guards this; extend it, don't weaken it.
- **Acrobat-compatible output only.** Formats, checks and calculations are written as
  Acrobat's own JavaScript: `AFNumber_*`, `AFPercent_*`, `AFDate_*`, `AFTime_*`,
  `AFSpecial_*`, `AFRange_Validate`, `AFSimple_Calculate`, and simplified field notation
  `/** BVCALC … EVCALC **/` followed by the JavaScript that computes it. Calculated
  fields go in `/AcroForm /CO`. No custom JavaScript, no XFA, no `/NeedAppearances`.
- **Kachet's reader is the contract.** `src/core/fieldformat.*` and `fieldcalc.*` are
  byte-for-byte copies of Kachet's. Every script Blankett writes must parse back through
  them as the same rule (`autotests/fieldscriptstest.cpp`). Change them in Kachet first.
- **Change a form's own fields key by key.** `FormWriter::writeForm` writes only what
  differs from what `FormReader` read; it never rebuilds a field. A field's own
  JavaScript (`customScripts`) is never rewritten. Fields `FormReader` locks are never
  touched. When a field moves in the tree, it takes what it inherited with it.
- **Nothing half done.** `FormWriter::addFields` and `writeForm` check every field before
  writing any and return no bytes on failure. Signed and encrypted PDFs are refused.

## Conventions (same as Kachet)

- C++20, Qt 6 / KF6, ECM. `blankettcore` holds PDF logic with no window; only it enables
  exceptions (qpdf throws).
- User-facing strings via `i18nc("@info", …)`, plain language, typographic quotes.
- Comments say why, in plain words. SPDX headers on every file.
- Tests run off-screen: `ctest --test-dir build`. Read written PDFs back with Poppler
  (what viewers use) and check structure with qpdf.
- Public repo: commits and PRs describe bugs generically; never name or describe the
  user's own documents. Branch and open a PR; don't push to `main` after the first commit.
