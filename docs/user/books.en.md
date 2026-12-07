## Appendix. Own books {#books}

An own book is a folder of Markdown text that the tutorial shows next to the built-in book. This is how lecture notes, a handbook for your own course or personal notes get into the program — with formulas, links to sections of the built-in book and to block cards.

### The book folder {#books-folder}

```
book.toml              format = 1, id, title, title_en
ru.md, en.md           the text; one language is enough
01-windows.en.md       a long book can be split into files NN-name.en.md
02-filters.en.md
```

| `book.toml` key | Meaning |
|---|---|
| `format` | version of the book format, `1` for now; the program will not open a book newer than itself and asks you to update Signals |
| `id` | book name for links: letters, digits, `-` and `_`, except the words `card`, `view`, `task` and `source`; without it the folder name is used |
| `title`, `title_en` | the title in Russian and in English |

`en.md` is read first, then the files `NN-name.en.md` in name order; the Russian text is gathered the same way from `ru.md` and `NN-name.ru.md`. If there is no text in one language, the other is shown in both interface languages.

### Sections and links {#books-sections}

The text uses the same Markdown as the built-in book: headings with `{#name}`, LaTeX formulas between `$…$` and `$$…$$`, tables, lists, code.

- A section of an own book is called `book:section`, for example `dsp2:windows`. Inside the book itself the short form works: `{#windows}` is looked up in this book first, then in the built-in one.
- `{#haar-walkthrough}` without a prefix leads to the built-in book; an own book cannot hide its sections.
- `{#dsp2:windows}` leads to the book `dsp2` from another book or from a course task.
- `[text](#windows)` is a link with its own text, `[FIR design](card:fir_design)` is a block card.
- Numbers like `§5.4` always point to the built-in book.

The contents of an own book list its `#` and `##` headings; `###` sections unfold under their chapter.

### Where the program finds books {#books-where}

| From | Visible |
|---|---|
| the `books/` folder in the settings folder ({#settings-dir}), one book per subfolder | always |
| `books = ["book"]` or `books = ["../dsp2-book"]` in `course.toml` | while the course is open; the path is relative to the course folder. The book may sit right inside the course folder, and then the course moves as one folder |
| "Open a book…" in the interface | until closed; remembered in the session |
| `--book folder` for `signals tui`, `signals book` and `signals learn` | in this run only |

### Books in the tutorial {#books-tui}

Once at least one own book is open, the line "Book: …" with the title of the open book appears above the tutorial contents, and the contents show only that book.

| Key | What it does |
|---|---|
| `k` or a click on the "Book" line | choose a book: the built-in one, own books, "Open a book…", "Close the book", "Copy to my books" |
| `O` | ask for a book folder and open it; `~` works in the path |
| `/` | search all books; each hit shows its book name, `Signals` for the built-in one |

An opened book is checked at once. If links or formulas have errors, a list of them with file and line appears — picking a line opens the file in the editor ({#settings-editor}) — and the book opens anyway.

Links move between books, `b` returns to the previous one. A section of an own book that tasks of the open course refer to has a "Tasks:" line at the bottom, like the built-in one.

Open books are remembered in the session (the `books` key in `session.toml`) and open again on the next start. "Close the book" removes it from the choice and from the session. "Copy to my books" puts it into the `books/` folder, after which it is always visible. The same commands are in the palette.

### Books on the command line {#books-cli}

```
signals book lint folder           check a book
signals book list                  books found, --json for programs
signals book show dsp2:windows     print a section, --json for programs
```

`book lint` checks `book.toml`, repeated section names, that every link finds a section or a card and that every formula parses. Errors name the file and line; the exit code on errors is 1. `signals learn lint` checks links from a course to sections of own books, including books from `books` in `course.toml`.

What own books lack: live numbers from the program (only block cards have them), pictures and downloading books from the internet.
