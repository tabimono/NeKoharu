//! Writes the reference the Blood port is compared with: a project whose
//! pages hold texts of every kind and layers of every blend, each text's
//! resolved layout as JSON lines, and each page drawn at 1:1.

use std::{io::Write as _, path::PathBuf};

use koharu_renderer::{Renderer, TextRun};
use koharu_scene::{Content, Edit, Hash, Op, Session};
use serde_json::{Value, json};

fn text(content: Value, language: &str, style: Value, frame: Value, vertical: bool) -> Value {
    json!({
        "kind": "text", "content": content, "language": language, "style": style, "frame": frame,
        "direction": if vertical { "vertical" } else { "horizontal" },
    })
}

fn boxed(x: f64, y: f64, w: f64, h: f64, fit: &str, anchor: &str) -> Value {
    json!({"box": {"bounds": {"x": x, "y": y, "width": w, "height": h}, "fit": fit, "anchor": anchor}})
}

fn balloon(cx: f64, cy: f64, rx: f64, ry: f64, fit: &str, anchor: &str) -> Value {
    let path = format!(
        "M{} {cy} A{rx} {ry} 0 1 0 {} {cy} A{rx} {ry} 0 1 0 {} {cy} Z",
        cx - rx,
        cx + rx,
        cx - rx
    );
    json!({"path": {"path": path, "fit": fit, "anchor": anchor}})
}

fn chars(family: Option<&str>, size: f64, more: Value) -> Value {
    let mut chars = json!({"size": size});
    if let Some(family) = family {
        chars["family"] = json!(family);
    }
    for (key, value) in more.as_object().expect("an object") {
        chars[key] = value.clone();
    }
    chars
}

fn pages() -> Vec<Vec<Value>> {
    let arial = |size: f64| json!({"chars": chars(Some("Arial"), size, json!({})), "align": "center"});
    let plain = |size: f64, align: &str| json!({"chars": chars(None, size, json!({})), "align": align});
    let stroked = json!({"chars": chars(Some("Noto Sans"), 34.0, json!({
        "weight": 700, "fill": [1.0, 0.9, 0.2, 1.0], "stroke": [0.1, 0.0, 0.3, 1.0], "stroke_width": 6.0})), "align": "center"});
    let latin = vec![
        text(json!("Incomprehensibilities"), "en", arial(40.0), boxed(20., 20., 200., 200., "shrink", "center"), false),
        text(json!("I can't believe it's already over."), "en", arial(38.0), balloon(560., 150., 180., 115., "shrink", "center"), false),
        text(json!("Привет, мир! Это довольно длинная реплика для пузыря, она должна переноситься."), "ru", arial(30.0), balloon(200., 400., 180., 130., "best", "center"), false),
        text(json!("A narration far too long for its small box"), "en", json!({"chars": chars(Some("Arial"), 20.0, json!({}))}), boxed(420., 300., 120., 40., "none", "start"), false),
        text(json!("Justified text spreads its spaces so that both edges of the paragraph stand straight."), "en",
            json!({"chars": chars(Some("Noto Serif"), 22.0, json!({})), "align": "justify", "line_height": 1.4}), boxed(420., 400., 300., 200., "shrink", "start"), false),
        text(json!("GROWING box keeps its width"), "en", stroked.clone(), boxed(60., 600., 260., 40., "grow", "start"), false),
        text(json!([{"insert": "Mixed ", "attributes": {}}, {"insert": "bold", "attributes": {"weight": 700}}, {"insert": " and "}, {"insert": "leaning", "attributes": {"italic": true, "size": 50.0}}, {"insert": " words", "attributes": {"tracking": 120.0, "fill": [0.8, 0.0, 0.0, 1.0]}}]), "en",
            arial(30.0), boxed(420., 640., 320., 200., "shrink", "end"), false),
        text(json!("Point text\nin two lines"), "en", plain(28.0, "end"), json!("point"), false),
        text(json!("שלום עולם, זה טקסט abc 123"), "he", plain(30.0, "start"), boxed(40., 850., 300., 120., "shrink", "start"), false),
        text(json!("مرحبا بالعالم هذا نص طويل"), "ar", plain(34.0, "center"), boxed(420., 850., 300., 120., "shrink", "center"), false),
        text(json!("Đây là một câu tiếng Việt khá dài để ngắt dòng"), "vi", plain(26.0, "center"), boxed(40., 1000., 220., 160., "shrink", "center"), false),
        text(json!("Der Donaudampfschifffahrtskapitän sprach."), "de", plain(40.0, "center"), balloon(560., 1080., 160., 110., "shrink", "center"), false),
        text(json!("สวัสดีชาวโลกนี่คือข้อความภาษาไทย"), "th", plain(28.0, "center"), boxed(40., 1190., 220., 120., "shrink", "center"), false),
        text(json!("Emoji 😀 and ♥ — “quotes”… fi ffl"), "en", plain(28.0, "center"), boxed(300., 1220., 420., 100., "shrink", "center"), false),
    ];
    let cjk = vec![
        text(json!("縦書き\n二行目"), "ja", plain(40.0, "start"), json!("point"), true),
        text(json!("そんなことを言われても、俺には「何も」できないんだよ……！？ 12月24日にNASAへ。"), "ja", plain(32.0, "start"), boxed(300., 40., 220., 300., "shrink", "center"), true),
        text(json!([{"insert": "漢字", "ruby": "かんじ"}, {"insert": "と"}, {"insert": "強調", "attributes": {"emphasis": "sesame"}}, {"insert": "の"}, {"insert": "例文", "ruby": "れいぶん"}]), "ja", plain(40.0, "start"), boxed(560., 40., 200., 300., "shrink", "start"), true),
        text(json!([{"insert": "横書き", "ruby": "よこがき"}, {"insert": "の行です。テスト（括弧）、続く。"}]), "ja", plain(30.0, "center"), boxed(40., 400., 280., 160., "shrink", "center"), false),
        text(json!("我不敢相信这一切已经结束了，你说呢？"), "zh-Hans", plain(32.0, "center"), balloon(560., 480., 150., 110., "shrink", "center"), false),
        text(json!("我不敢相信這一切已經結束了，你說呢？"), "zh-Hant", plain(32.0, "center"), boxed(40., 600., 200., 260., "best", "center"), true),
        text(json!("정말 믿을 수가 없어, 벌써 끝났다니 말이야!"), "ko", plain(32.0, "center"), balloon(520., 740., 170., 110., "shrink", "center"), false),
        text(json!([{"insert": "上"}, {"insert": "ABC", "attributes": {"orientation": "upright"}}, {"insert": "下"}, {"insert": "35", "attributes": {"orientation": "tate_chu_yoko"}}, {"insert": "Hello", "attributes": {"orientation": "sideways"}}]), "ja", plain(36.0, "start"), boxed(40., 900., 120., 420., "none", "start"), true),
        text(json!("ドドドド"), "ja", json!({"chars": chars(None, 80.0, json!({"stroke": [1.0, 1.0, 1.0, 1.0], "stroke_width": 10.0, "fill": [0.7, 0.0, 0.1, 1.0]}))}), boxed(300., 920., 400., 140., "none", "center"), false),
        text(json!([{"insert": "圏点"}, {"insert": "強調", "attributes": {"emphasis": "dot"}}, {"insert": "横"}]), "ja", plain(36.0, "start"), boxed(300., 1100., 300., 100., "shrink", "start"), false),
    ];
    let mut turned = text(json!("Turned text"), "en", arial(36.0), boxed(0., 0., 240., 80., "shrink", "center"), false);
    turned["transform"] = json!([[0.9, -0.4, 120.0], [0.4, 0.9, 80.0]]);
    let mut leaned = text(json!("PERSPECTIVE"), "en", stroked, boxed(0., 0., 300., 100., "shrink", "center"), false);
    leaned["transform"] = json!([[1.0, 0.1, 380.0], [0.05, 1.0, 300.0], [0.0009, 0.0004, 1.0]]);
    vec![latin, cjk, vec![turned, leaned]]
}

fn run(run: &TextRun) -> Value {
    json!({
        "range": [run.range.start, run.range.end], "face": run.post_script_name, "faux_bold": run.faux_bold,
        "faux_italic": run.faux_italic, "size": run.size, "fill": run.fill.components,
        "stroke": run.stroke.map(|(color, width)| json!([color.components, width])), "tracking": run.tracking,
    })
}

fn main() -> anyhow::Result<()> {
    let out = PathBuf::from(std::env::args().nth(1).expect("an output folder"));
    fs_err::create_dir_all(&out)?;
    let path = out.join("golden.khr");
    let _ = Session::remove(&path);
    let mut session = Session::create(&path, koharu_scene::Meta::default())?;
    let apply = |session: &mut Session, ops: Vec<Value>| -> anyhow::Result<_> {
        let ops = ops.into_iter().map(serde_json::from_value::<Op>).collect::<Result<_, _>>()?;
        Ok(session.apply(Edit { label: "golden".to_owned(), ops })?)
    };
    let size = json!({"width": 800, "height": 1360});
    for (index, layers) in pages().into_iter().enumerate() {
        let mut ops = vec![json!({"op": "add_page", "id": "$p", "index": index, "size": size})];
        for (at, layer) in layers.into_iter().enumerate() {
            ops.push(json!({"op": "add_layer", "page": "$p", "index": at, "layer": layer}));
        }
        apply(&mut session, ops)?;
    }

    // A page of pixels: a scan, then rasters of every blend, masks, groups, and shapes.
    let scan = image::RgbaImage::from_fn(800, 1360, |x, y| {
        image::Rgba([(x * 255 / 799) as u8, (y * 255 / 1359) as u8, ((x ^ y) & 255) as u8, 255])
    });
    let mut png = Vec::new();
    scan.write_to(&mut std::io::Cursor::new(&mut png), image::ImageFormat::Png)?;
    let file = Hash::of(&png);
    let mut ops = vec![
        json!({"op": "add_file", "bytes": png}),
        json!({"op": "add_page", "id": "$p", "index": 3, "background": file, "name": "scan"}),
    ];
    let blends = [
        "normal", "multiply", "screen", "overlay", "darken", "lighten", "color_dodge", "color_burn", "hard_light",
        "soft_light", "difference", "exclusion", "hue", "saturation", "color", "luminosity",
    ];
    let mut index = 0;
    for (at, blend) in blends.iter().enumerate() {
        let (x, y) = ((at % 4) as i32 * 190 + 30, (at / 4) as i32 * 190 + 30);
        let pixels: Vec<u8> = (0..150u32 * 150)
            .flat_map(|i| [(i % 150) as u8, 200, (i / 150) as u8, ((i % 150) * 255 / 149) as u8])
            .collect();
        let id = format!("$r{at}");
        ops.push(json!({"op": "add_layer", "id": id, "page": "$p", "index": index, "layer":
            {"kind": "raster", "offset": {"x": x, "y": y}, "blend": blend, "opacity": 0.8}}));
        ops.push(json!({"op": "write_pixels", "layer": id, "rect": {"x": 0, "y": 0, "width": 150, "height": 150}, "pixels": pixels}));
        index += 1;
    }
    let shape = |path: &str, fill: Value, stroke: Value| json!({"kind": "shape", "path": path, "fill": fill, "stroke": stroke, "fill_rule": "even_odd"});
    ops.push(json!({"op": "add_layer", "id": "$g", "page": "$p", "index": index, "layer": {"kind": "group", "blend": "multiply", "opacity": 0.7}}));
    ops.push(json!({"op": "add_layer", "page": "$p", "parent": "$g", "index": 0, "layer":
        shape("M100 850 C200 750 300 950 400 850 L400 1000 L100 1000 Z M150 900 L250 900 L250 960 L150 960 Z", json!([1.0, 0.5, 0.0, 1.0]), json!({"color": [0.0, 0.0, 1.0, 0.5], "width": 12.0}))}));
    ops.push(json!({"op": "add_layer", "id": "$s", "page": "$p", "parent": "$g", "index": 1, "layer":
        shape("M300 900 L600 900 L600 1100 L300 1100 Z", json!([0.0, 0.8, 0.3, 0.6]), Value::Null)}));
    for (at, mode) in ["add", "subtract"].iter().enumerate() {
        let id = format!("$m{at}");
        ops.push(json!({"op": "add_layer", "id": id, "page": "$p", "parent": "$s", "index": at, "layer":
            {"kind": "mask", "mode": mode, "offset": {"x": 280 + at as i32 * 90, "y": 880 + at as i32 * 60}}}));
        let pixels: Vec<u8> = (0..200u32 * 200)
            .map(|i| {
                let (dx, dy) = ((i % 200) as f32 - 100.0, (i / 200) as f32 - 100.0);
                (255.0 * (1.0 - (dx.hypot(dy) - 80.0) / 20.0).clamp(0.0, 1.0)) as u8
            })
            .collect();
        ops.push(json!({"op": "write_pixels", "layer": id, "rect": {"x": 0, "y": 0, "width": 200, "height": 200}, "pixels": pixels}));
    }
    ops.push(json!({"op": "add_layer", "page": "$p", "index": index + 1, "layer":
        {"kind": "image", "file": file, "transform": [[0.25, -0.05, 560.0], [0.05, 0.25, 1000.0]]}}));
    // Letters over a cleaned block.
    let block = |content: &str| json!({"content": content, "language": "en", "style": {"chars": {"family": "Arial", "size": 30.0}, "align": "center"},
        "frame": {"box": {"bounds": {"x": 40.0, "y": 1120.0, "width": 300.0, "height": 160.0}, "anchor": "center"}}});
    ops.push(json!({"op": "add_layer", "id": "$b", "page": "$p", "index": index + 2, "layer": {"kind": "block", "source": block("原文"), "translation": block("Cleaned and lettered")}}));
    ops.push(json!({"op": "write_pixels", "layer": "$b.mask", "rect": {"x": 40, "y": 1120, "width": 300, "height": 160}, "pixels": vec![255u8; 300 * 160]}));
    ops.push(json!({"op": "write_pixels", "layer": "$b.cleanup", "rect": {"x": 0, "y": 1100, "width": 360, "height": 200}, "pixels": ([255u8, 250, 240, 255].repeat(360 * 200))}));
    apply(&mut session, ops)?;

    let renderer = Renderer::new();
    let project = session.project();
    let mut lines = fs_err::File::create(out.join("layout.jsonl"))?;
    for (index, page) in project.pages().enumerate() {
        fs_err::write(out.join(format!("page{index}.json")), serde_json::to_string(page)?)?;
        for layer in project.layers_of(page.id)? {
            let text = match &layer.content {
                Content::Text(text) => Some(text.as_ref()),
                Content::Block(block) => block.translation.as_ref(),
                _ => None,
            };
            let Some(text) = text else { continue };
            let Some(set) = renderer.layout(&project, layer.id, text)? else { continue };
            let line = json!({
                "page": index, "layer": layer.id, "text": text.content.text(),
                "runs": set.runs.iter().map(run).collect::<Vec<_>>(), "ruby": set.ruby.iter().map(run).collect::<Vec<_>>(),
                "emphasis": set.emphasis.iter().map(run).collect::<Vec<_>>(),
                "frame": [set.frame.x0, set.frame.y0, set.frame.x1, set.frame.y1], "scale": set.scale,
                "lines": set.lines.iter().map(|r| [r.x0, r.y0, r.x1, r.y1]).collect::<Vec<_>>(),
                "hyphens": set.hyphens, "overflowed": set.overflowed, "baseline": set.baseline, "rtl": set.rtl,
                "line_height": set.line_height, "uncovered": set.uncovered,
            });
            writeln!(lines, "{line}")?;
        }
        renderer.render(&session, page.id)?.rasterize()?.image.save(out.join(format!("page{index}.png")))?;
    }
    Ok(())
}
