<!-- SPDX-FileCopyrightText: 2026 David Christensen -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Blankett roadmap

Blankett is to be a KDE Scribus that never mangles a PDF. This plan goes through what
Scribus does, area by area, and orders it into phases. Each phase ends with something
you can use. The Scribus features listed are from Scribus 1.6. When a phase starts,
check each one against Scribus itself before building it.

One rule shapes every phase: **what a PDF already has stays byte for byte.** Scribus
imports a PDF by rebuilding its pages. Blankett adds to them instead: fields, and later
text, shapes and images in new content streams that Blankett records so it can change
or remove them later. New documents start from blank pages that Blankett makes itself.

## Done: fill-in fields on an existing PDF

- **Field kinds:** text fields, check boxes, radio buttons, drop-downs, list boxes and
  signature fields.
- **Formats and checks:** Acrobat's formats, ranges and required fields.
- **Calculations:** sums, products, averages, minimums, maximums and simplified field
  notation, in the order you set.
- **Editing fields:** a form's own fields can be edited in place. Renaming a field
  updates the calculations that use it. Fields can be copied, pasted and duplicated,
  with names that count on.
- **Look:** border and background colours, and appearances drawn the way Acrobat draws
  them.
- **Around the page:** undo for everything, and a Pages panel.

## Phase 1: a design program's layout

Scribus: rulers along the page, a Properties palette, an Outline palette, a Layers
palette, a Pages palette and an Undo History.

- Rulers on the top and left edges, in the chosen unit, with the pointer's position
  marked on them.
- A **Properties** panel shaped like Scribus's, with sections for position and size,
  shape, line, colours and the field's own settings. It replaces today's field panel.
- An **Outline** panel: every page and everything on it by name, including the form's
  grey fields. Click an entry to go to it and select it. Filter by name.
- An **Undo History** panel.
- Menus arranged like Scribus's (File, Edit, Item, Insert, Page, View, Extras, Windows),
  done the KDE way.

## Phase 2: placing things exactly

Scribus: units, X/Y/W/H and rotation in the Properties palette, a grid, guides, snapping,
and an Align and Distribute palette.

- **Units:** points, millimetres, centimetres, inches and picas, chosen per document
  and remembered.
- **Exact numbers:** type X, Y, width and height in the Properties panel, measured from
  a chosen reference point. Fields can't rotate within the page, so rotation is shown
  but locked.
- **Multiple selection:** drag a box around fields to select them, Shift+click to add
  one, then move, nudge and resize them together.
- **Grid and guides:** a grid, guides dragged out of the rulers, and a **Guides**
  dialog for rows and columns of guides. Snapping to the grid, guides, page edges,
  margins and other objects, each one switchable.
- **Align and distribute:** align left, right, top, bottom or centre, and space objects
  evenly. Relative to the first selected object, the last, the page, the margins or a
  guide.
- **Size:** make several objects the same width or height.
- **Multiple duplicate:** Scribus's Multiple Duplicate. Make N copies at a set gap or in
  a grid, with names that count on (a table of fields in one step).
- **Measure:** a measuring tool.
- **Lock:** lock an object so it can't be moved by accident.

## Phase 3: field dialogs and the rest of PDF forms

Scribus: a tabbed Field Properties dialog (Appearance, Options, Format, Keystroke,
Validate, Calculate, Actions), push buttons, and text and link annotations.

- **Field Properties dialog:** a tabbed dialog like Scribus's, opened by double-clicking
  a field. The quick settings stay in the Properties panel.
- **Appearance:** font, size and colour; border width and style (solid, dashed,
  beveled, inset, underline); the check mark's shape; hidden, printed and visibility
  settings.
- **Push buttons:** a caption, an icon, and what clicking does (reset the form, submit
  it, open a link, go to a page). This means editing the form's own buttons too, which
  are grey today.
- **Link annotations:** links to a page or a web address.
- **Tab order:** the order the cursor moves through the fields, set by clicking the
  fields in turn.
- **More of the locked kinds:** a field shown in more than one place, and lists whose
  items have separate export values.
- **Keystroke and Validate:** these stay with Acrobat's `AF` functions. Scribus allows
  any JavaScript there; Blankett doesn't, because Kachet and other readers only run
  Acrobat's own functions.
- **Release 0.1.0** after this phase: a form designer that feels like Scribus. Before
  tagging, someone with Acrobat checks a test form. Then come translations, CI,
  AppStream screenshots and the KDE announcement. After the release, every PR starts
  with a GitHub issue.

## Phase 4: page content

Scribus: text frames, image frames, shapes (rectangle, ellipse, polygon), lines,
Bézier curves, freehand lines, arcs and spirals, with line styles, fills and
transparency.

- **Shapes and lines:** rectangles, ellipses, polygons and lines, with stroke width and
  style, colours, fill, opacity and corner rounding. These are drawn into a new content
  stream for the page.
- **Text frames:** text with a font, size, colour, alignment and line spacing.
  - Standard fonts are written as real text. Other fonts are embedded with only the
    characters used, as Kachet does.
  - Text can be edited on the page.
- **Image frames:** PNG, JPEG and SVG, scaled and cropped within the frame. Each
  picture is stored once, however many times it is placed.
- **Editing later:** everything Blankett adds is recorded in the file. Opening the PDF
  again brings it back ready to change, the way Kachet's additions do. The PDF's own
  content stays fixed.
- **Arrange:** stacking order (bring forward, send back), grouping and ungrouping.
- **Layers:** shown, printed, locked. In the PDF they are written as optional content
  groups.

## Phase 5: documents of your own

Scribus: New Document (page size, margins, bleeds, facing pages), templates, master
pages, inserting, deleting, moving and importing pages, sections and page numbers.

- **New document:** choose the page size, orientation, margins and bleed. Blankett
  writes the blank PDF itself.
- **Pages:** insert, delete, duplicate, move, and import pages from another PDF. Imported
  pages are copied as they are, never rebuilt.
- **Master pages:** shared content such as headers, footers and logos, with automatic
  page numbers and sections.
- **Facing pages:** two-page spreads.
- **Templates:** start a new document from a saved one.

## Phase 6: text in depth

Scribus: paragraph and character styles, text that flows between linked frames, the
Story Editor, hyphenation, spell checking, a glyph picker, OpenType features, tables,
and Lorem Ipsum filler text.

- **Styles:** paragraph and character styles, kept per document.
- **Linked frames:** text flows from one frame into the next, across pages.
- **Story Editor:** a window for writing long text away from the page.
- **Spelling:** KDE's Sonnet spell checker and hyphenation.
- **Glyphs:** a glyph and special-character picker.
- **Tables:** tables made of cells, including cells that hold fields.
- **Filler text:** placeholder text.

## Phase 7: colour and output

Scribus: colour swatches and spot colours, gradients, ICC colour management, PDF/X and
PDF/A export, the Preflight Verifier, printing and print preview.

- **Colour:** swatches per document, spot colours, gradients and transparency.
- **Colour management:** ICC profiles, and soft proofing on screen.
- **Preflight:**
  - Blankett checks a document before you send it: fields with no name, calculations
    that use missing fields, text that overflows its field or frame, pictures with too
    low a resolution, and missing fonts.
  - PDF/A and PDF/X checks where the original PDF allows them. A PDF whose own pages
    break the standard can't be made to meet it without rebuilding them, so Blankett
    says so rather than rebuild.
- **Printing:** print and print preview, including the fields' appearances.

## Phase 8: everything else Scribus has

- **Scrapbook:** objects kept for reuse across documents.
- **Barcodes:** QR codes and barcodes.
- **Import:** SVG and EPS pictures as vector graphics.
- **Scripting:** Scribus uses Python; Blankett would offer a scripting interface, with
  the details decided when this phase comes.
- **Document information:** title, author and keywords, and accessibility tags.
- **Find and Replace:** in names, text and field properties.

## Deliberately different from Scribus

- **Opening a PDF never rebuilds it.** Scribus can edit a PDF's own text because it
  rebuilds the pages, and that is how it mangles forms. Blankett leaves a PDF's own
  content alone. Only what Blankett added can be edited.
- **The PDF is the document.** Scribus works in its own `.sla` files and exports a PDF.
  Blankett opens and saves PDFs directly, with a record of its own objects inside, so
  there is no separate export step to forget.
- **No custom form JavaScript.** Only Acrobat's own functions are used, so forms work in
  readers that don't run custom scripts, such as Kachet and Okular.
