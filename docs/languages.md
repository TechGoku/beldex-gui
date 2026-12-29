# Languages

English, German, Spanish, French, Brazilian Portuguese and Russian: the languages of the Electron wallet.

## How it works

- Texts in QML are in `qsTr()`, in C++ in `tr()`, always as whole sentences with `%1`, and `%n` for counts. The English text is the key.
- `translations/beldex-gui_<code>.ts` holds one language each; the build packs them into the program. `beldex-gui_en.ts` only holds
  the English plurals.
- `src/main/Language.h` picks the language (Settings › Appearance, and the start screen) and changes it at once. "System" follows the
  computer.
- Messages from Beldex core and the engine arrive in English. `src/libwalletqt/CoreMessages.h` lists the ones a user is likely to
  meet, so that they can be translated; others are shown as they come.
- Cyrillic letters come from DejaVu Sans Mono (`fonts/`), as Michroma and Space Mono have none.
- Amounts stay in the 1,234.56 form and dates YYYY-MM-DD everywhere, so an amount can't be misread. Seed words stay English.

## After changing a text in the app

    cmake --build <build dir> --target update_translations
    scripts/check-translations.py        # lists what is missing or has wrong placeholders; CI runs it too

Translate the new entries in the `.ts` files (by hand, or with Qt Linguist), then look at the pages in each language with
`scripts/check-layout.py` (its header says how): it finds texts that are cut off or drawn over each other.

## Still to do

- **A native speaker should read each language once.** The translations were made and then checked by a second pass, but not by a
  native speaker. Terms worth a look: "sweep", "mint", "restore height", "seed offset" and "prune".
- Rare messages from Beldex core that are not in the list above are still English.
