// CustomCampaignBotsGui - single-file picker for assigning stock head, body, back
// and leg parts to native campaign AI roster slots (CustomCampaignBots mod).
//
// Double-click or run with no arguments to open the window.
// `--dump` prints the catalog, resolved paths, and current INI as JSON.
// `--game <path>` selects the game folder and remembers it.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::collections::{BTreeMap, HashMap};
use std::ffi::OsStr;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::SystemTime;

mod catalog;
mod pickerview;
mod slotview;
mod theme;

mod thumbs {
    include!(concat!(env!("OUT_DIR"), "/thumbs_gen.rs"));
}

use catalog::{Catalog, Selection, Slots, CATEGORY_COUNT, PREFIXES, SLOT_COUNT};

pub struct Picker {
    pub slot: usize,
    pub cat: usize,
    pub query: String,
    pub open: bool,
    /// The recolor each tile will assign; its banner art shows that color.
    pub banner_colors: HashMap<String, u8>,
}

pub struct Rng(u64);

impl Rng {
    fn new() -> Self {
        let seed = SystemTime::now()
            .duration_since(SystemTime::UNIX_EPOCH)
            .map(|d| d.as_nanos() as u64)
            .unwrap_or(0x2545_F491_4BBF_4A81);
        Rng(seed | 1)
    }
    fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x
    }
    fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
}

pub struct App {
    pub exe_dir: PathBuf,
    pub research_dir: Option<PathBuf>,
    pub game_root: Option<PathBuf>,
    pub settings_path: PathBuf,
    pub names_path: PathBuf,
    pub presets_path: PathBuf,
    pub catalog: Catalog,
    pub slots: Slots,
    pub invalid: Vec<String>,
    pub status: String,
    pub status_error: bool,
    pub dirty: bool,
    pub picker: Option<Picker>,
    pub tex_cache: HashMap<String, egui::TextureHandle>,
    pub names: HashMap<String, String>,
    pub names_mtime: Option<SystemTime>,
    pub presets: BTreeMap<String, Slots>,
    pub preset_name: String,
    pub pending_folder_dialog: bool,
    pub first_update: bool,
    pub rng: Rng,
}

fn looks_like_game(path: &Path) -> bool {
    path.join(r"nativePC\arcXmlTmpPC\CustomParts").is_dir()
}

fn detect_game_root(exe_dir: &Path) -> Option<PathBuf> {
    let parent = exe_dir.parent()?;
    let mut candidates = Vec::new();
    if parent.file_name() == Some(OsStr::new("CustomCampaignBotsResearch")) {
        if let Some(grand) = parent.parent() {
            candidates.push(grand.to_path_buf());
        }
    }
    candidates.push(parent.to_path_buf());
    candidates.push(exe_dir.to_path_buf());
    candidates.into_iter().find(|p| looks_like_game(p))
}

fn detect_research_dir(exe_dir: &Path) -> Option<PathBuf> {
    let parent = exe_dir.parent()?;
    for candidate in [exe_dir, parent] {
        if candidate.join("plugin.cpp").is_file()
            || candidate
                .join("build")
                .join("Release")
                .join("CustomCampaignBots.dll")
                .is_file()
        {
            return Some(candidate.to_path_buf());
        }
    }
    None
}

#[derive(serde::Serialize, serde::Deserialize, Default)]
struct Settings {
    #[serde(default)]
    game_root: Option<std::path::PathBuf>,
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>) -> Self {
        theme::apply_fonts(&cc.egui_ctx);
        theme::apply_style(&cc.egui_ctx);
        let exe_dir = std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(|p| p.to_path_buf()))
            .unwrap_or_else(|| PathBuf::from("."));
        let settings_path = exe_dir.join("CustomCampaignBotsGui.json");
        let settings: Settings = fs::read_to_string(&settings_path)
            .ok()
            .and_then(|text| serde_json::from_str(&text).ok())
            .unwrap_or_default();
        let game_root = settings
            .game_root
            .filter(|p| looks_like_game(p))
            .or_else(|| detect_game_root(&exe_dir));
        let research_dir = detect_research_dir(&exe_dir);
        let names_path = exe_dir.join("parts-names.json");
        let presets_path = exe_dir.join("presets.json");
        let mut app = App {
            exe_dir,
            research_dir,
            game_root: game_root.clone(),
            settings_path,
            names_path: names_path.clone(),
            presets_path,
            catalog: game_root
                .as_ref()
                .map(|p| catalog::scan_catalog(p))
                .unwrap_or_default(),
            slots: Default::default(),
            invalid: Vec::new(),
            status: String::from("Ready"),
            status_error: false,
            dirty: false,
            picker: None,
            tex_cache: HashMap::new(),
            names: HashMap::new(),
            names_mtime: None,
            presets: BTreeMap::new(),
            preset_name: String::new(),
            pending_folder_dialog: false,
            first_update: true,
            rng: Rng::new(),
        };
        if game_root.is_some() {
            let (slots, invalid) = catalog::read_ini(&app.ini_path(), &app.catalog);
            app.slots = slots;
            app.invalid = invalid;
            if !app.invalid.is_empty() {
                // the warning strip carries the news
            } else if app.ini_path().is_file() {
                app.status = format!("Loaded {}", app.ini_path().display());
            } else {
                app.status = format!(
                    "No INI at {} yet - press Save to create it",
                    app.mods_dir().display()
                );
            }
        }
        app.ensure_names_file();
        app.load_names();
        app.load_presets();
        app
    }

    /// In-game customization banner (fabric strip) for a part stem and color.
    /// Falls back to any other color letter when the requested one is absent.
    pub fn banner(
        &mut self,
        ctx: &egui::Context,
        stem: &str,
        color: u8,
    ) -> Option<egui::TextureHandle> {
        let start = (color % 4) as usize;
        for idx in [start, 0, 1, 2, 3] {
            let key = format!("{}_{}", stem, b"abcd"[idx] as char);
            if let Some(tex) = self.tex_cache.get(&key) {
                return Some(tex.clone());
            }
            if let Some(bytes) = thumbs::banner_bytes(&key) {
                let image = image::load_from_memory(bytes).ok()?;
                let rgba = image.to_rgba8();
                let (width, height) = rgba.dimensions();
                let color_image = egui::ColorImage::from_rgba_unmultiplied(
                    [width as usize, height as usize],
                    rgba.as_raw(),
                );
                let tex = ctx.load_texture(&key, color_image, egui::TextureOptions::LINEAR);
                self.tex_cache.insert(key, tex.clone());
                ctx.request_repaint();
                return Some(tex);
            }
        }
        None
    }

    pub fn tex(&mut self, ctx: &egui::Context, id: &str) -> Option<egui::TextureHandle> {
        if let Some(tex) = self.tex_cache.get(id) {
            return Some(tex.clone());
        }
        let bytes = thumbs::thumb_bytes(id)?;
        let image = image::load_from_memory(bytes).ok()?;
        let rgba = image.to_rgba8();
        let (width, height) = rgba.dimensions();
        let color_image = egui::ColorImage::from_rgba_unmultiplied(
            [width as usize, height as usize],
            rgba.as_raw(),
        );
        let tex = ctx.load_texture(id, color_image, egui::TextureOptions::LINEAR);
        self.tex_cache.insert(id.to_string(), tex.clone());
        ctx.request_repaint();
        Some(tex)
    }

    pub fn status_ok(&mut self, message: &str) {
        self.status = message.to_string();
        self.status_error = false;
    }

    pub fn status_err(&mut self, message: &str) {
        self.status = message.to_string();
        self.status_error = true;
    }

    pub fn mods_dir(&self) -> PathBuf {
        self.game_root
            .as_ref()
            .map(|root| root.join("Mods").join("CustomCampaignBots"))
            .unwrap_or_else(|| PathBuf::from("Mods/CustomCampaignBots"))
    }

    pub fn ini_path(&self) -> PathBuf {
        self.mods_dir().join("CustomCampaignBots.ini")
    }

    pub fn dll_installed(&self) -> Option<bool> {
        self.game_root
            .as_ref()
            .map(|_| self.mods_dir().join("CustomCampaignBots.dll").is_file())
    }

    pub fn set_game_root(&mut self, path: PathBuf, persist: bool) {
        if !looks_like_game(&path) {
            self.status_err(&format!(
                "{} has no nativePC\\arcXmlTmpPC\\CustomParts",
                path.display()
            ));
            return;
        }
        self.game_root = Some(path);
        if persist {
            let settings = Settings {
                game_root: self.game_root.clone(),
            };
            if let Ok(text) = serde_json::to_string_pretty(&settings) {
                let _ = fs::write(&self.settings_path, text);
            }
        }
        self.rescan();
    }

    pub fn rescan(&mut self) {
        if self.game_root.is_none() {
            return;
        }
        self.catalog = catalog::scan_catalog(self.game_root.as_ref().unwrap());
        let (slots, invalid) = catalog::read_ini(&self.ini_path(), &self.catalog);
        if !self.dirty {
            self.slots = slots;
        }
        // Drop any on-screen selection the archives no longer support.
        let mut dropped = Vec::new();
        for slot in 0..SLOT_COUNT {
            for cat in 0..CATEGORY_COUNT {
                if let Some(sel) = self.slots[slot][cat] {
                    let ok = self.catalog.cats[cat].iter().any(|v| {
                        v.set == sel.set
                            && v.variant == sel.variant
                            && v.colors.contains(&sel.color)
                    });
                    if !ok {
                        self.slots[slot][cat] = None;
                        dropped.push(format!(
                            "{}{:02x}{:02x}{:02x}",
                            PREFIXES[cat].0, sel.set, sel.variant, sel.color
                        ));
                    }
                }
            }
        }
        self.invalid = invalid;
        if !dropped.is_empty() {
            self.invalid.push(format!(
                "Removed selections no longer available: {}",
                dropped.join(", ")
            ));
        }
        let counts: Vec<usize> = self.catalog.cats.iter().map(|c| c.len()).collect();
        self.status_ok(&format!(
            "CustomParts scanned: {} head, {} body, {} back, {} leg outfits",
            counts[0], counts[1], counts[2], counts[3]
        ));
    }

    fn ensure_names_file(&self) {
        if self.names_path.is_file() {
            return;
        }
        let template = serde_json::json!({
            "_README": "Edit the value for any part id to give that part a friendly name in the picker; the raw id shows if blank. The running app reloads this file when it changes.",
            "_note": "Keys are six-character CustomParts stems like hd2901. Add or remove keys freely.",
            "hd2901": "",
        });
        if let Ok(text) = serde_json::to_string_pretty(&template) {
            let _ = fs::write(&self.names_path, format!("{text}\n"));
        }
    }

    fn load_names(&mut self) {
        let Ok(metadata) = fs::metadata(&self.names_path) else {
            return;
        };
        let modified = metadata.modified().ok();
        if modified.is_some() && modified == self.names_mtime {
            return;
        }
        self.names_mtime = modified;
        match fs::read_to_string(&self.names_path)
            .ok()
            .and_then(|text| serde_json::from_str::<HashMap<String, String>>(&text).ok())
        {
            Some(map) => {
                self.names = map
                    .into_iter()
                    .filter(|(key, value)| !key.starts_with('_') && !value.trim().is_empty())
                    .map(|(key, value)| (key.to_lowercase(), value))
                    .collect();
            }
            None => self.status_err("parts-names.json is not valid JSON; aliases paused"),
        }
    }

    fn load_presets(&mut self) {
        if let Some(map) = fs::read_to_string(&self.presets_path)
            .ok()
            .and_then(|text| serde_json::from_str::<BTreeMap<String, Slots>>(&text).ok())
        {
            self.presets = map;
        }
    }

    fn save_presets(&mut self) {
        if let Ok(text) = serde_json::to_string_pretty(&self.presets) {
            let _ = fs::write(&self.presets_path, format!("{text}\n"));
        }
    }

    fn save_preset(&mut self) {
        let name = self.preset_name.trim().to_string();
        if name.is_empty() {
            self.status_err("Type a preset name first");
            return;
        }
        self.presets.insert(name.clone(), self.slots);
        self.save_presets();
        self.status_ok(&format!("Saved look '{}'", name));
    }

    pub fn save_ini(&mut self) {
        let Some(_root) = self.game_root.clone() else {
            self.status_err("Choose the game folder first (top right)");
            return;
        };
        let dir = self.mods_dir();
        if fs::create_dir_all(&dir).is_err() {
            self.status_err(&format!("Cannot create {}", dir.display()));
            return;
        }
        let path = dir.join("CustomCampaignBots.ini");
        match fs::write(&path, catalog::render_ini(&self.slots)) {
            Ok(()) => {
                self.dirty = false;
                self.status_ok(&format!(
                    "Saved {} - restart the game to apply",
                    path.display()
                ));
            }
            Err(error) => self.status_err(&format!("Save failed: {}", error)),
        }
    }

    pub fn deploy(&mut self) {
        let Some(_root) = self.game_root.clone() else {
            self.status_err("Choose the game folder first (top right)");
            return;
        };
        let Some(research) = self.research_dir.clone() else {
            self.status_err("CustomCampaignBotsResearch build folder not found next to this exe");
            return;
        };
        let source = research
            .join("build")
            .join("Release")
            .join("CustomCampaignBots.dll");
        if !source.is_file() {
            self.status_err(
                "CustomCampaignBots.dll is not built - build the Win32 Release target first",
            );
            return;
        }
        let dir = self.mods_dir();
        if fs::create_dir_all(&dir).is_err() {
            self.status_err(&format!("Cannot create {}", dir.display()));
            return;
        }
        match fs::copy(&source, dir.join("CustomCampaignBots.dll")) {
            Ok(_) => {
                if !self.ini_path().is_file() {
                    self.save_ini();
                } else {
                    self.status_ok(&format!(
                        "Deployed {}",
                        dir.join("CustomCampaignBots.dll").display()
                    ));
                }
            }
            Err(error) => self.status_err(&format!("Deploy failed: {}", error)),
        }
    }

    fn randomize_slot(&mut self, slot: usize) {
        for cat in 0..CATEGORY_COUNT {
            let options = &self.catalog.cats[cat];
            if options.is_empty() {
                continue;
            }
            let variant = &options[self.rng.below(options.len())];
            let color = variant.colors[self.rng.below(variant.colors.len())];
            self.slots[slot][cat] = Some(Selection {
                set: variant.set,
                variant: variant.variant,
                color,
            });
        }
        self.dirty = true;
        self.status_ok(&format!("Rolled a random look for slot {}", slot));
    }
}

impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        if self.first_update {
            self.first_update = false;
            if self.game_root.is_none() {
                self.pending_folder_dialog = true;
            }
        }
        if self.pending_folder_dialog {
            self.pending_folder_dialog = false;
            if let Some(dir) = rfd::FileDialog::new()
                .set_title("Select your Lost Planet 2 folder")
                .pick_folder()
            {
                self.set_game_root(dir, true);
            }
        }
        self.load_names();
        if ctx.input_mut(|i| i.consume_key(egui::Modifiers::CTRL, egui::Key::S)) {
            self.save_ini();
        }
        self.show_top(ctx);
        self.show_warnings(ctx);
        self.show_bottom(ctx);
        if self.picker.is_some() {
            // Slots pin to the top; the picker fills all remaining space as the
            // central panel, so no blank band is left between them.
            self.show_slots_panel(ctx);
            self.show_picker(ctx);
        } else {
            self.show_main(ctx);
        }
    }
}

fn run_dump() -> i32 {
    let args: Vec<String> = std::env::args().collect();
    let game_arg = args
        .iter()
        .position(|a| a == "--game")
        .and_then(|i| args.get(i + 1))
        .map(PathBuf::from);
    let exe_dir = std::env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(|p| p.to_path_buf()))
        .unwrap_or_else(|| PathBuf::from("."));
    let game_root = game_arg
        .filter(|p| looks_like_game(p))
        .or_else(|| detect_game_root(&exe_dir));
    let Some(root) = game_root else {
        eprintln!("error: game folder not found; pass --game <path>");
        return 2;
    };
    let catalog = catalog::scan_catalog(&root);
    let mods = root.join("Mods").join("CustomCampaignBots");
    let (slots, invalid) = catalog::read_ini(&mods.join("CustomCampaignBots.ini"), &catalog);
    let report = serde_json::json!({
        "game_root": root,
        "ini": mods.join("CustomCampaignBots.ini"),
        "dll_installed": mods.join("CustomCampaignBots.dll").is_file(),
        "embedded_thumbs": thumbs::THUMB_IDS.len(),
        "catalog": {
            "head": catalog.cats[0],
            "body": catalog.cats[1],
            "back": catalog.cats[2],
            "legs": catalog.cats[3],
        },
        "slots": slots,
        "warnings": invalid,
    });
    println!("{}", serde_json::to_string_pretty(&report).unwrap());
    0
}

fn main() -> eframe::Result {
    let args: Vec<String> = std::env::args().collect();
    if args.iter().any(|a| a == "--dump") {
        std::process::exit(run_dump());
    }
    if let Some(index) = args.iter().position(|a| a == "--game") {
        if let Some(path) = args.get(index + 1) {
            // Persist before the window opens so the first frame sees it.
            let exe_dir = std::env::current_exe()
                .ok()
                .and_then(|p| p.parent().map(|p| p.to_path_buf()))
                .unwrap_or_else(|| PathBuf::from("."));
            let settings = Settings {
                game_root: Some(PathBuf::from(path)),
            };
            if let Ok(text) = serde_json::to_string_pretty(&settings) {
                let _ = fs::write(exe_dir.join("CustomCampaignBotsGui.json"), text);
            }
        }
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1240.0, 900.0])
            .with_min_inner_size([980.0, 720.0])
            .with_title("CustomCampaignBots - campaign AI part picker"),
        ..Default::default()
    };
    eframe::run_native(
        "CustomCampaignBots",
        options,
        Box::new(|cc| Ok(Box::new(App::new(cc)))),
    )
}
