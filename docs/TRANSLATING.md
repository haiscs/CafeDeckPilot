# Translating

Each file in [`app/lang`](../app/lang) is a list of pairs: the English text and its translation.

```json
"Restart": "Reiniciar",
"Open {0}": "Abrir {0}",
```

- Change only the text on the right.
- Keep `{0}`, `{1}`… They are replaced with names and numbers, and can change places.
- Texts that start with a lowercase letter are errors, shown after another text. Keep them short.

Regional variants have only what changes: `fr-CA` starts from `fr-FR`, `es-ES` from `es-419`, and `en-GB`
from the English in the code.

The texts the console shows on its own screen, messages and settings, are in
[`plugin/src/i18n.cpp`](../plugin/src/i18n.cpp). Use the same words as in the window.

## Adding a language

1. Copy a complete file, such as `de.json`, and translate it.
2. Add it to `LANGS` in [`app/src/i18n.rs`](../app/src/i18n.rs), and to `LANGUAGES` in
   `plugin/src/i18n.cpp` if the Wii U has it.
3. Run `cargo test` in `app`. It tells you what is missing and what doesn't fit.
