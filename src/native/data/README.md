The dictionaries words break by, unchanged from the crates the Rust app used:

- `hyphens/*.bin`: hyphenation tries of [hypher](https://github.com/typst/hypher) 0.1.8 (MIT or Apache-2.0), compiled from the [hyph-utf8](https://github.com/hyphenation/tex-hyphen) patterns.
- `jieba.txt`, `jieba-hmm.txt`: the word list and the character model of [jieba](https://github.com/fxsjy/jieba), from [jieba-rs](https://github.com/messense/jieba-rs) 0.12.0 (MIT). The list must stay sorted by byte: it is searched in place.
- `pyvi.crfsuite`, `pyvi-words.txt`: the model and word list of [pyvi](https://github.com/trungtv/pyvi) (MIT, copyright 2016 Viet-Trung Tran), from `vi-tokenizer` 0.1.0.
