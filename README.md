<p align="center"><img src="assets/icon.svg" width="96" alt=""></p>

<h1 align="center">Tsurugi</h1>

<p align="center">A local-first manga translator, written in <a href="https://github.com/anomalyco/blood"><b>Blood</b></a>.</p>

This is a native rewrite of [koharu-rs/koharu](https://github.com/koharu-rs/koharu): the same features and the same `.khr` projects, without a web view. The Rust and TypeScript version it was checked against is [in the history](https://github.com/tabimono/Tsurugi/tree/09d0e7c10fac5ba9d4154f072111ae11cb4d57eb).

Tsurugi finds the text on a page, reads it, removes it, translates it, and sets the translation in its place.

> [!NOTE]
> Tsurugi runs its vision models and LLMs **locally** on your machine. Pages and text leave it only through a hosted provider or a cloud GPU you choose.

## Features

- Projects from PNG, JPEG, WebP, AVIF, and JPEG XL images, archives, and PDFs, with long webtoon strips cut into pages and embedded ICC profiles, such as Adobe RGB, converted to sRGB
- Gallery for finding series on built-in manga sites and opening a chapter as a project; a [Suwayomi](https://github.com/Suwayomi/Suwayomi-Server) library shows there too, and takes finished translations back
- Selective pipeline for detection, OCR, translation, and inpainting at page or project scope
- Detection, segmentation, and OCR for panels, speech bubbles, text, and sound effects, reading Japanese, Chinese, Korean, and English manga text
- Local GGUF inference and hosted providers for LLM translation, including ChatGPT, GitHub Copilot, and Grok sign-in
- Generative inpainting for source-text removal and artwork reconstruction, on your own GPU or on one rented in your [Modal](https://modal.com/) or [Kaggle](https://www.kaggle.com/) account
- Proofreading for correcting OCR and translation output
- GPU-based canvas with Photoshop-style tools, from Lasso and Magic Wand to Clone Stamp, and pen pressure, for cleanup, text placement, and page composition
- Multilingual text shaping and layout with automatic fitting, font fallback, vertical CJK, ruby, and right-to-left text
- PNG, JPEG, WebP, AVIF, JPEG XL, CBZ, PDF, and layered PSD export for flattened delivery and layered editing
- Reader for reading a project as a book, two pages at a time
- Agent-driven workflow with an MCP server for AI agents

## Download

From the [latest release](https://github.com/tabimono/Tsurugi/releases/latest):

- **Linux** x86-64, any processor since 2009, glibc 2.38 or newer: make `Tsurugi-x86_64.AppImage` executable and run it.
- **Windows** 10 or newer, x64, any processor since 2009: run `Tsurugi-setup.exe`. It isn't signed, so SmartScreen may ask first: *More info*, then *Run anyway*.

Models are downloaded when they are first used. When there is a newer version, the app offers it and updates itself.

## Hardware

Language models, PaddleOCR-VL, and the generative inpainting models run on the GPU through Vulkan, or on the CPU without one. Detection, the other OCR models, and LaMa run on the CPU.

## Machine Learning Models

Tsurugi uses separate models for detection, OCR, inpainting, and translation.

### Computer Vision Models

Detection, OCR, and inpainting models are selected separately.

#### Detection and Layout

The detection model finds panels, speech bubbles, text, and sound effects, with a mask over each text's glyphs.

- [Koharu Layout HighRes](https://huggingface.co/mayocream/koharu-layout-highres)

#### OCR

OCR reads source text from detected regions.

- [manga-ocr-ar-experimental](https://huggingface.co/muscgab/manga-ocr-ar-experimental)
- [Baberu OCR](https://huggingface.co/genshiai-daichi/baberu-ocr)
- [Hayai OCR](https://huggingface.co/JustANormalTinkerer/hayai-ocr-v2.7-supernova)
- [PaddleOCR-VL 1.8 manga](https://huggingface.co/mayocream/PaddleOCR-VL-1.8-manga-GGUF)

#### Inpainting

Inpainting reconstructs the image behind source text before the translation is rendered.

- [LaMa](https://huggingface.co/mayocream/lama-manga)
- [FLUX.3 Image Klein](https://huggingface.co/unsloth/flux-3-image-klein-GGUF)
- [Qwen-Image 2.1 Turbo](https://huggingface.co/unsloth/Qwen-Image-2.1-Turbo-GGUF)
- [Qwen-Image 2.1 Uncensored](https://huggingface.co/chatrlabs/Qwen-Image-2.1-Uncensored-Omni-Quantized)
- [Ideogram 4.6 dev](https://huggingface.co/leejet/Ideogram-4.6-dev-GGUF)

### Large Language Models

Translation can use a local language model or a remote API.

#### Translation Models

- [Index-Translate](https://huggingface.co/collections/IndexTeam/index-translate): 2B, 9B, 35B-A3B preview
- [Hy-MT3](https://huggingface.co/collections/tencent/hy-mt3): 1.8B, 7B, 30B-A3B
- [PLaMo 3 Translate](https://huggingface.co/collections/pfnet/plamo-3-translate): 0.8B, 2B, 8B, 31B
- [Sakura](https://huggingface.co/SakuraLLM/Sakura-14B-Qwen3-v2.0beta1-GGUF): 14B v2.0 beta

#### General-Purpose Local Models

- [Gemma 4 QAT](https://huggingface.co/collections/unsloth/gemma-4-qat): E2B, E4B, 12B, 26B-A4B, 31B
- [Qwen 3.5](https://huggingface.co/collections/unsloth/qwen35): 0.8B, 2B, 4B, 9B, 27B, 35B-A3B
- [Qwen 3.6](https://huggingface.co/collections/unsloth/qwen36): 27B, 35B-A3B
- [Qwen 3.8](https://huggingface.co/collections/unsloth/qwen38): 27B
- [Qwen 4](https://huggingface.co/collections/unsloth/qwen4): 35B-A3B
- [Muse Glimmer 1.5](https://huggingface.co/unsloth/Muse-Glimmer-1.5-30B-GGUF): 30B
- [Inkling 2 Mini](https://huggingface.co/unsloth/Inkling-2-Mini-GGUF): 26B-A5B

#### Uncensored Local Models

[HauhauCS](https://huggingface.co/HauhauCS)'s uncensored Gemma 4 (E2B, E4B, 12B, 26B-A4B, 31B), Qwen 3.5 (2B, 4B, 9B), Qwen 3.6 (27B, 35B-A3B), Qwen 3.8 (27B), and Qwen 4 (35B-A3B), and [AtomicChat](https://huggingface.co/AtomicChat/Muse-Glimmer-1.5-30B-Uncensored-GGUF)'s uncensored Muse Glimmer 1.5 (30B).

#### Cloud Providers (BYOK)

Hosted LLM providers with an API key: [OpenAI](https://platform.openai.com/), [Anthropic](https://www.anthropic.com/api), [Google Gemini](https://ai.google.dev/), [xAI](https://docs.x.ai/developers), [DeepSeek](https://platform.deepseek.com/), [MiniMax](https://platform.minimax.io/), [Moonshot AI](https://platform.kimi.ai/), [Z.ai](https://docs.z.ai/), [Mistral AI](https://docs.mistral.ai/), [Xiaomi MiMo](https://platform.xiaomimimo.com/), [Cohere](https://docs.cohere.com/), [OpenRouter](https://openrouter.ai/), [OpenCode Zen](https://opencode.ai/zen), [OpenCode Go](https://opencode.ai/go), [Groq](https://console.groq.com/docs), [Together AI](https://docs.together.ai/), [Hugging Face](https://huggingface.co/docs/inference-providers), [Venice](https://docs.venice.ai/), and [Doubleword](https://docs.doubleword.ai/).

With a sign-in to [Modal](https://modal.com/docs/guide/endpoints), its shared model endpoints too, which its free credits don't cover.

Subscriptions with sign-in: ChatGPT, [GitHub Copilot](https://github.com/features/copilot), and Grok with a SuperGrok or X Premium plan.

#### Self-Hosted Providers

Ollama and LM Studio, at their local addresses or a base URL you set, and one OpenAI-compatible endpoint at its base URL.

## Building

Both builds are made on Linux and need only [Podman](https://podman.io/) and [Blood](https://github.com/anomalyco/blood); the first one builds the image with everything else.

```bash
# Linux x86-64: out/Tsurugi-x86_64.AppImage
scripts/blood build app.main -o out/tsurugi
scripts/appimage

# Windows x64: out/Tsurugi-setup.exe
scripts/windows
```

Building for Windows downloads Microsoft's headers and libraries and accepts their license.

Run a package's tests with `scripts/blood test src/canvas`.

## License

Copyright 2025-2026 Mayo Takanashi and Koharu contributors.

Tsurugi is dual-licensed under the [MIT License](LICENSE-MIT) or the
[Apache License, Version 2.0](LICENSE-APACHE), at your option. Its interface is set in IBM Plex Mono and its name in Anton, both under the [SIL Open Font License](assets/licenses/fonts.txt).
