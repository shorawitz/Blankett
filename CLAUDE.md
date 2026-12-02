# Blankett: rules for agents

Blankett adds AcroForm fields to existing PDFs. Kachet (github.com/shorawitz/kachet) is its
sibling that fills them in; keep the two consistent in style and behaviour.

## Never break these

- **Edit in place with qpdf; never redraw or re-render a page.** Do not touch page
  `/Contents`, fonts, XObjects or images. Only the AcroForm, fields, widget annotations
  (page `/Annots`) and their appearance streams may be added or changed.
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
