use std::fs;
use std::path::Path;

use serde::{Deserialize, Serialize};

pub const SLOT_COUNT: usize = 4;
pub const CATEGORY_COUNT: usize = 4;
pub const PREFIXES: [(&str, &str); CATEGORY_COUNT] = [
    ("hd", "Head"),
    ("bd", "Body"),
    ("bk", "Back"),
    ("lg", "Legs"),
];

#[derive(Clone, Debug, Serialize)]
pub struct Variant {
    /// CustomParts stem without color, e.g. `hd2901`.
    pub id: String,
    pub set: u8,
    pub variant: u8,
    /// Color indices whose `...CC.arc` exists next to the base archive.
    pub colors: Vec<u8>,
}

#[derive(Default)]
pub struct Catalog {
    pub cats: [Vec<Variant>; CATEGORY_COUNT],
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Selection {
    pub set: u8,
    pub variant: u8,
    pub color: u8,
}

pub type Slots = [[Option<Selection>; CATEGORY_COUNT]; SLOT_COUNT];

fn code_ok(code: &str) -> bool {
    !code.is_empty() && code.len() <= 8 && code.chars().all(|c| c.is_ascii_hexdigit())
}

/// Mirrors the plugin's ParsePart rules plus its PartOnDisk check: a part is
/// assignable when set is 0x20..=0x2f except 0x2e, color <= 3, and both the
/// base and the color archive are present in CustomParts.
pub fn validate_code(code: &str, catalog: &Catalog) -> Result<(usize, Selection), String> {
    let Some(cat) = PREFIXES.iter().position(|(p, _)| code.starts_with(p)) else {
        return Err("name must start with hd, bd, bk, or lg".to_string());
    };
    let rest = &code[2..];
    if rest.len() != 6 || !rest.chars().all(|c| c.is_ascii_hexdigit()) {
        return Err(format!(
            "{} must be six hex digits after the prefix, like {}0100",
            code, PREFIXES[cat].0
        ));
    }
    let set = u8::from_str_radix(&rest[0..2], 16).unwrap();
    let variant = u8::from_str_radix(&rest[2..4], 16).unwrap();
    let color = u8::from_str_radix(&rest[4..6], 16).unwrap();
    if !(0x20..=0x2f).contains(&set) || set == 0x2e {
        return Err(format!(
            "set {:02x} cannot be assigned to roster slots",
            set
        ));
    }
    if color > 3 {
        return Err("color must be 00 to 03".to_string());
    }
    let found = catalog.cats[cat]
        .iter()
        .find(|v| v.set == set && v.variant == variant)
        .ok_or_else(|| format!("{}.arc is not present in CustomParts", &code[0..6]))?;
    if !found.colors.contains(&color) {
        return Err(format!(
            "{}{:02x}.arc is missing in CustomParts",
            &code[0..6],
            color
        ));
    }
    Ok((
        cat,
        Selection {
            set,
            variant,
            color,
        },
    ))
}

pub fn scan_catalog(game_root: &Path) -> Catalog {
    let dir = game_root
        .join("nativePC")
        .join("arcXmlTmpPC")
        .join("CustomParts");
    let mut catalog = Catalog::default();
    let Ok(entries) = fs::read_dir(&dir) else {
        return catalog;
    };
    // (category, set, variant) -> collected colors; base-only stems start empty.
    let mut bases: Vec<(usize, u8, u8)> = Vec::new();
    let mut color_sets: [Vec<(u8, u8, u8)>; CATEGORY_COUNT] = Default::default();
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() || path.extension().and_then(|e| e.to_str()) != Some("arc") {
            continue;
        }
        let Some(stem) = path.file_stem().and_then(|s| s.to_str()) else {
            continue;
        };
        let stem = stem.to_lowercase();
        let Some(cat) = PREFIXES.iter().position(|(p, _)| stem.starts_with(p)) else {
            continue;
        };
        let rest = &stem[2..];
        if !code_ok(rest) {
            continue;
        }
        match rest.len() {
            4 => bases.push((
                cat,
                u8::from_str_radix(&rest[0..2], 16).unwrap(),
                u8::from_str_radix(&rest[2..4], 16).unwrap(),
            )),
            6 => {
                color_sets[cat].push((
                    u8::from_str_radix(&rest[0..2], 16).unwrap(),
                    u8::from_str_radix(&rest[2..4], 16).unwrap(),
                    u8::from_str_radix(&rest[4..6], 16).unwrap(),
                ));
            }
            _ => {}
        }
    }
    for (cat, set, variant) in bases {
        if !(0x20..=0x2f).contains(&set) || set == 0x2e {
            continue; // the plugin rejects these outright
        }
        let colors: Vec<u8> = (0..=3u8)
            .filter(|c| {
                color_sets[cat]
                    .iter()
                    .any(|(s, v, cc)| *s == set && *v == variant && *cc == *c)
            })
            .collect();
        if colors.is_empty() {
            continue; // nothing the plugin could load
        }
        catalog.cats[cat].push(Variant {
            id: format!("{}{:02x}{:02x}", PREFIXES[cat].0, set, variant),
            set,
            variant,
            colors,
        });
    }
    for cat in 0..CATEGORY_COUNT {
        catalog.cats[cat].sort_by_key(|v| (v.set, v.variant));
    }
    catalog
}

/// Reads the mod INI. Short codes (`hd2901`) expand to color 00 like the
/// plugin does. Values the plugin would reject are returned as warnings.
pub fn read_ini(path: &Path, catalog: &Catalog) -> (Slots, Vec<String>) {
    let mut slots: Slots = Default::default();
    let mut warnings = Vec::new();
    let Ok(text) = fs::read_to_string(path) else {
        return (slots, warnings);
    };
    let mut section = String::new();
    for line in text.lines() {
        let line = line.trim();
        if line.is_empty() || line.starts_with(';') {
            continue;
        }
        if line.starts_with('[') {
            section = match line.find(']') {
                Some(end) => line[1..end].trim().to_lowercase(),
                None => String::new(),
            };
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        if !section.starts_with("slot") {
            continue;
        }
        let Ok(index) = section[4..].trim().parse::<usize>() else {
            continue;
        };
        if index >= SLOT_COUNT {
            continue;
        }
        let cat = match key.trim().to_lowercase().as_str() {
            "head" => 0,
            "body" => 1,
            "back" => 2,
            "legs" => 3,
            _ => {
                warnings.push(format!("{}: unknown key '{}'", section, key.trim()));
                continue;
            }
        };
        let raw = value.trim().to_lowercase();
        if raw.is_empty() {
            slots[index][cat] = None;
            continue;
        }
        let expanded = if raw.len() == 6 {
            format!("{raw}00")
        } else {
            raw.clone()
        };
        match validate_code(&expanded, catalog) {
            Ok((code_cat, sel)) if code_cat == cat => slots[index][cat] = Some(sel),
            Ok((code_cat, _)) => warnings.push(format!(
                "Slot{} {}: '{}' is a {} code; it only works in the {} key",
                index,
                key.trim(),
                raw,
                PREFIXES[code_cat].1,
                PREFIXES[cat].1
            )),
            Err(why) => warnings.push(format!("Slot{} {}: '{}' — {}", index, key.trim(), raw, why)),
        }
    }
    (slots, warnings)
}

/// Emits the INI the plugin reads: `;` comments, [SlotN] sections, explicit
/// eight-character stems, CRLF. Empty value keeps the stock appearance.
pub fn render_ini(slots: &Slots) -> String {
    let mut out = String::new();
    out.push_str("; CustomCampaignBots - written by CustomCampaignBotsGui.\r\n");
    out.push_str(
        "; Native campaign roster slots. An empty value keeps the original appearance.\r\n",
    );
    out.push_str(
        "; Use a CustomParts archive stem with no extension. The last two digits are color.\r\n",
    );
    for index in 0..SLOT_COUNT {
        out.push_str(&format!("\r\n[Slot{}]\r\n", index));
        for cat in 0..CATEGORY_COUNT {
            let value = match slots[index][cat] {
                Some(sel) => format!(
                    "{}{:02x}{:02x}{:02x}",
                    PREFIXES[cat].0, sel.set, sel.variant, sel.color
                ),
                None => String::new(),
            };
            out.push_str(&format!("{}={}\r\n", PREFIXES[cat].1, value));
        }
    }
    out
}
