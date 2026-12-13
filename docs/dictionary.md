# Dictionary

Look up words while reading an EPUB using an offline StarDict dictionary stored on the SD card.

## Supported Format

The reader supports **StarDict** dictionaries. When searching for dictionaries online, look for "StarDict format" or files with `.dict`, `.idx`, and `.ifo` extensions.

A dictionary folder must contain one or more complete file sets. Each set uses
one filename stem and contains:

- `.idx` — word index (required, **must be uncompressed** — a `.idx.gz` will not work; decompress it on your computer with `gzip -d` first)
- `.dict` or `.dict.dz` — definition data (`.dict.dz` is supported as-is; entries are decompressed on the fly during lookup)
- `.syn` — synonym index (optional; maps alternate spellings and irregular forms to their headword)
- `.ifo` — metadata (optional)

Not supported: dictionaries with 64-bit index offsets (`idxoffsetbits=64` in the `.ifo` — rare, and rejected with an error).

## Setting Up a Dictionary

1. Copy your dictionary folder(s) to `/dictionaries/` on the SD card, e.g. `/dictionaries/english/webster.idx` + `webster.dict.dz`. A hidden `/.dictionaries/` folder (dot-prefixed) works the same way, for keeping it out of the file browser.
2. Open **Settings → Reader → Dictionary** on the device.
3. Select a dictionary from the list, or **None** to disable lookups.

The Dictionary setting only appears when at least one usable dictionary folder exists. To use Wiktionary and Wikipedia together, put both StarDict file sets in the same folder and select that folder. The reader searches every set in case-insensitive filename-stem order. Prefix every file in a set consistently (for example, `00-wiktionary.*` and `10-wikipedia.*`) to choose the order in the results list.

## Looking Up a Word

On a touch device with reader touch controls enabled, hold a word until it highlights. Lift your finger to look up that word, or drag to another word on the same page and lift to look up the whole selection.

To start a lookup from the controls:

- Open the reader menu (**Confirm**) and choose **Look Up**.
- Or set **Settings → Controls → Long-press Menu** to "Dictionary", then hold **Confirm** (~0.4s) on the reading page.

One word on the page becomes highlighted:

1. Use **Left/Right** to move between words in reading order, and the side **Up/Down** buttons to jump between lines.
2. Press **Confirm** to look up the highlighted word.
3. Press **Back** to return to the reader.

On the very first lookup with a dictionary (and again whenever the `.idx` or `.syn` source file changes), the reader shows *"Indexing dictionary…"* while it builds small sidecar files next to them — a `.qidx` for the word index, and a `.sidx` when a `.syn` synonym file is present. Each sidecar is rebuilt independently, only when its own source changes. This takes a few seconds for large dictionaries and makes all subsequent lookups fast. The sidecars can be deleted safely at any time — they will simply be rebuilt.

### How Lookup Works

1. **Direct match** — each dictionary returns the headwords that match the text, including ASCII case variants. The exact spelling appears first within that dictionary. Surrounding punctuation is ignored.
2. **Synonyms** — on a miss, if the dictionary ships a `.syn` file, alternate spellings and irregular forms recorded there are resolved to their headword (e.g. `oxen` → `ox`, `colour` → `color`). This step is skipped if the `.sidx` sidecar could not be built (e.g. transient low memory during indexing); the dictionary otherwise stays usable, and the build is retried the next time it is opened.
3. **Stemming** — still no match: common English word forms are retried automatically: possessives and plurals (`dogs` → `dog`, `stories` → `story`) and verb endings (`walked` → `walk`, `running` → `run`, `making` → `make`).
4. **Not found** — a short popup appears and you return to word selection.

## The Definition Screen

From a book, the first match opens immediately. From a definition, the reader prefers a match in the dictionary you're reading, including one you selected by cycling through results. If that dictionary has no match, the first available result opens. The preference lasts only for that lookup.

When there are other hits, tap **more results** under the headword or press **Confirm** to open the list. The list keeps its usual order and highlights the current match. It shows each headword and the filename stem of its dictionary. Choosing another result opens it on its first page.

The definition screen shows the matched headword at the top and the definition text below, with a page counter for long definitions.

HTML dictionaries that declare `sametypesequence=h` use the EPUB text-layout engine for semantic formatting such as headings, bold, italics, lists, and line breaks. Images and CSS styling are ignored. Definitions that are too large or cannot be laid out within the available memory fall back to plain text.

- With swipe page turns enabled, swipe to turn definition pages. Use the front **Left/Right** buttons to cycle results when there are several matches.
- With button page turns, use the page buttons to read the definition. On a touch device, swipe horizontally to cycle results.
- Hold a word in a definition to look it up. In a formatted definition, drag before lifting to select a phrase. In plain text, the lookup uses the single word you held.
- Press **Back** or swipe right from the left edge to close the definition.

## Read a full Wikipedia article

Offline lookups and cycling between matches stay entirely on the device. To read more, open the definition with the spelling and capitalization you want. The online action uses that headword as the English Wikipedia article title. It works with any dictionary, including the [Wikipedia summaries](../scripts/wikipedia_stardict/README.md).

- **One match** — tap **Wikipedia** directly below the headword or press **Confirm**.
- **Several matches** — tap **more results** below the headword or press **Confirm**, then choose **Wikipedia** at the end of the list. Its subtitle shows the title that will be sent.

The reader connects to Wi-Fi and requests the article from English Wikipedia over HTTPS. **Back** cancels during the transfer. When the download finishes, the reader turns Wi-Fi off and lays out pages as you read. Use the usual page buttons or touch controls. With long-press chapter skipping enabled, hold a page button to jump ten pages. The counter shows the total once the last page has been laid out.

While reading a full article, hold a word until it highlights. Drag before lifting to select a phrase on the same page. With buttons, press **Confirm** to select a word, move with the directional buttons, then press **Confirm** again.

The reader sends the selection directly to English Wikipedia as an article title. For example, selecting **Alexander the Great** on the **Alexander** page opens the full article. This works independently of any offline Wikipedia dictionary. Selecting text in a StarDict summary still searches locally.

If the new article cannot be downloaded, the reader tries your offline dictionaries. Press **Back** to close the definition and resume the previous article. Cancelling the connection or download also keeps your place. A successful download replaces the previous article.

The reading view keeps headings, paragraphs, bold, italics, bullet lists, and link text. It omits images, interactive links, most navigation and citation lists, and infoboxes. Table rows are reduced to text. Downloads over 32 MiB stop with an error.

**Back** from an article returns to the saved book position. To make room for Wi-Fi, opening the article closes the dictionary screens. The reader alternates between `article.xhtml.tmp` and `article.next.tmp` in `/.crosspoint/` during downloads. It removes the unused copy after each transfer and clears both files plus `article.pages.tmp` and `article.offsets.tmp` on exit or at the next boot after power loss. Opening an article again requires a fresh download.

## Where to find dictionaries

> credit to https://github.com/koreader/koreader/wiki/Dictionary-support for the list.

- The [reader.dict](https://www.reader-dict.com) (ex "BoboTiG/ebook-reader-dict") project provides StarDict version of daily dumps of [Wiktionary](https://www.wiktionary.org/) monolingual dictionaries for a variety of languages. It also provides [non-free multilingual](https://www.reader-dict.com) dictionaries.
- The [WikDict](https://www.wikdict.com) project provides free bilingual dictionaries based on [Wiktionary](https://www.wiktionary.org/) for a lot of language pairs. StarDict versions can be [downloaded from here](https://download.wikdict.com/dictionaries/stardict/).
- The [`Vuizur/Wiktionary-Dictionaries`](https://github.com/Vuizur/Wiktionary-Dictionaries) repository contains dictionaries based on [Wiktionary](https://www.wiktionary.org/) from many languages to English, including English-English.
- The [DictInfo](https://www.dictinfo.com/) website provides outdated monolingual dictionaries based on [Wiktionary](https://www.wiktionary.org/).
- The [Firedict site](https://tuxor1337.frama.io/firedict/dictionaries.html) contains a list of freely available dictionaries.
- [wiktionary_stardict](https://xxyzz.github.io/wiktionary_stardict/): update monthly.
- [Fictionaries](https://fictionary.gumroad.com/) provides dictionaries for various speculative fiction books and series.
- [World Factbooks Archive](https://github.com/MilkMp/CIA-World-Factbooks-Archive-1990-2025) provides 36 years of CIA's World Factbook dictionaries in StarDict format.
- [StarDict-Hebrew](https://github.com/Uri-Tauber/StarDict-Hebrew) Hebrew-English StarDict versions of Babylon dictionaries.
