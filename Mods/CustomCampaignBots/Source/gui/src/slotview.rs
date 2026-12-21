use egui::{pos2, vec2, Align2, Color32, FontId, Frame, Pos2, Rect, RichText, Sense, Stroke, Ui};

use std::collections::HashMap;

use crate::catalog::{PREFIXES, SLOT_COUNT};
use crate::pickerview::{category_label, paint_cross, selection_code, selection_stem, UV_RECT};
use crate::theme::*;
use crate::{App, Picker};

impl App {
    pub fn show_top(&mut self, ctx: &egui::Context) {
        egui::TopBottomPanel::top("top")
            .frame(
                Frame::new()
                    .fill(BG)
                    .inner_margin(egui::Margin::symmetric(16, 10)),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.horizontal(|ui| {
                            ui.spacing_mut().item_spacing.x = 4.0;
                            ui.label(RichText::new("CUSTOM").size(19.0));
                            ui.label(RichText::new("CAMPAIGN BOTS").size(19.0).color(ORANGE));
                        });
                        ui.label(
                            RichText::new("Campaign AI roster part picker")
                                .small()
                                .color(MUTED),
                        );
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let save_label = if self.dirty { "Save*" } else { "Save" };
                        if ui
                            .add(
                                egui::Button::new(
                                    RichText::new(save_label)
                                        .strong()
                                        .color(Color32::from_rgb(0x24, 0x19, 0x0e)),
                                )
                                .fill(ORANGE)
                                .stroke(Stroke::new(1.0_f32, ORANGE)),
                            )
                            .on_hover_text("Write CustomCampaignBots.ini (Ctrl+S)")
                            .clicked()
                        {
                            self.save_ini();
                        }
                        if ui
                            .button("Deploy plugin")
                            .on_hover_text(
                                "Copy CustomCampaignBots.dll into Mods\\CustomCampaignBots",
                            )
                            .clicked()
                        {
                            self.deploy();
                        }
                        if ui.button("Game folder...").clicked() {
                            self.pending_folder_dialog = true;
                        }
                        ui.add_space(10.0);
                        let (color, dot) = if self.status_error {
                            (WARN_TEXT, "●")
                        } else {
                            (OK_TEXT, "●")
                        };
                        ui.label(
                            RichText::new(format!("{} {}", dot, self.status))
                                .small()
                                .color(color),
                        );
                    });
                });
            });
    }

    pub fn show_warnings(&mut self, ctx: &egui::Context) {
        if self.invalid.is_empty() {
            return;
        }
        egui::TopBottomPanel::top("warnings")
            .frame(
                Frame::new()
                    .fill(WARN_BG)
                    .inner_margin(egui::Margin::symmetric(16, 8)),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        for line in self.invalid.iter().take(3) {
                            ui.label(RichText::new(line).small().color(WARN_TEXT));
                        }
                        if self.invalid.len() > 3 {
                            ui.label(
                                RichText::new(format!("+{} more", self.invalid.len() - 3))
                                    .small()
                                    .color(WARN_TEXT),
                            );
                        }
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.button("Dismiss").clicked() {
                            self.invalid.clear();
                        }
                    });
                });
            });
    }

    pub fn show_main(&mut self, ctx: &egui::Context) {
        egui::CentralPanel::default().show(ctx, |ui| self.show_slots_content(ui, false));
    }

    /// With the picker open, the slot cards become a top panel so the picker
    /// can take the whole remaining window as its own central panel.
    pub fn show_slots_panel(&mut self, ctx: &egui::Context) {
        egui::TopBottomPanel::top("slots-panel").show(ctx, |ui| self.show_slots_content(ui, true));
    }

    fn show_slots_content(&mut self, ui: &mut Ui, in_panel: bool) {
        if self.game_root.is_none() {
            ui.add_space(80.0);
            ui.vertical_centered(|ui| {
                ui.label(
                    RichText::new("Choose your Lost Planet 2 folder")
                        .size(20.0)
                        .color(Color32::from_rgb(0xb7, 0xc4, 0xd5)),
                );
                ui.add_space(8.0);
                ui.label(
                    RichText::new(
                        "The picker scans the game's CustomParts archives so it only\n\
                         offers outfits the mod can actually load.",
                    )
                    .color(MUTED),
                );
                ui.add_space(16.0);
                if ui.button("Select folder...").clicked() {
                    self.pending_folder_dialog = true;
                }
            });
            return;
        }
        ui.horizontal(|ui| {
            ui.label(
                RichText::new(
                    "Roster slots 1-3 are the usual AI partners. An empty category keeps \
                     the native look. The mod reads the INI at game start, so restart to apply changes.",
                )
                .small()
                .color(MUTED),
            );
        });
        ui.add_space(8.0);
        egui::ScrollArea::horizontal()
            .auto_shrink([false, in_panel])
            .show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.spacing_mut().item_spacing.x = 12.0;
                    for slot in 0..SLOT_COUNT {
                        self.show_card(ui, slot);
                    }
                });
            });
    }

    fn show_card(&mut self, ui: &mut Ui, slot: usize) {
        Frame::new()
            .fill(PANEL)
            .corner_radius(8.0)
            .stroke(Stroke::new(1.0_f32, LINE))
            .inner_margin(12.0)
            .show(ui, |ui| {
                ui.vertical(|ui| {
                    ui.set_width(TILE * 2.0 + 26.0);
                    ui.horizontal(|ui| {
                        ui.label(RichText::new(format!("SLOT {}", slot)).strong().size(15.0));
                        ui.label(
                            RichText::new(if slot == 0 {
                                "first roster entry"
                            } else {
                                "usual bot slot"
                            })
                            .small()
                            .color(MUTED),
                        );
                    });
                    ui.add_space(8.0);
                    for pair in [(0usize, 1usize), (2, 3)] {
                        ui.horizontal(|ui| {
                            ui.spacing_mut().item_spacing.x = 6.0;
                            self.show_tile(ui, slot, pair.0);
                            self.show_tile(ui, slot, pair.1);
                        });
                        ui.add_space(6.0);
                    }
                    ui.add_space(4.0);
                    ui.horizontal(|ui| {
                        egui::ComboBox::from_id_salt(("copy-menu", slot))
                            .selected_text(RichText::new("Copy from...").small())
                            .show_ui(ui, |ui| {
                                for src in 0..SLOT_COUNT {
                                    if src == slot {
                                        continue;
                                    }
                                    let filled = self.slots[src].iter().any(|t| t.is_some());
                                    let text = format!(
                                        "Slot {}{}",
                                        src,
                                        if filled { "" } else { " (empty)" }
                                    );
                                    if ui
                                        .selectable_label(false, RichText::new(text).small())
                                        .clicked()
                                    {
                                        self.slots[slot] = self.slots[src];
                                        self.dirty = true;
                                        self.status_ok(&format!(
                                            "Slot {} now copies slot {}",
                                            slot, src
                                        ));
                                    }
                                }
                            });
                        if ui.button(RichText::new("Random").small()).clicked() {
                            self.randomize_slot(slot);
                        }
                        if ui
                            .button(RichText::new("Clear All").small())
                            .on_hover_text("Reset every category in this slot")
                            .clicked()
                        {
                            self.slots[slot] = Default::default();
                            self.dirty = true;
                            self.status_ok(&format!(
                                "Slot {} set back to its defaults - press Save to write the INI",
                                slot
                            ));
                        }
                    });
                });
            });
    }

    fn show_tile(&mut self, ui: &mut Ui, slot: usize, cat: usize) {
        let selection = self.slots[slot][cat];
        let stem = selection.map(|sel| selection_stem(cat, sel));
        let w = TILE;
        let h = TILE + 40.0;
        let (rect, resp) = ui.allocate_exact_size(vec2(w, h), Sense::click());
        let img = Rect::from_min_size(rect.min, vec2(w, TILE));
        let painter = ui.painter();
        painter.rect_filled(img, 5.0, PANEL2);
        match (selection, &stem) {
            (Some(sel), Some(stem)) => {
                if let Some(tex) = self.tex(ui.ctx(), stem) {
                    painter.image(
                        tex.id(),
                        img,
                        Rect::from_min_max(Pos2::ZERO, Pos2::new(1.0, 1.0)),
                        Color32::WHITE,
                    );
                }
                let _ = sel;
            }
            _ => {
                painter.text(
                    img.center(),
                    Align2::CENTER_CENTER,
                    "Default",
                    FontId::proportional(12.0),
                    MUTED,
                );
            }
        }
        let stroke = if resp.hovered() {
            Stroke::new(1.5_f32, ORANGE)
        } else {
            Stroke::new(1.0_f32, Color32::from_rgb(0x33, 0x3b, 0x46))
        };
        painter.rect_stroke(
            Rect::from_min_size(rect.min, vec2(w, TILE)),
            5.0,
            stroke,
            egui::StrokeKind::Inside,
        );
        // caption: category + code, then the game's own banner for the chosen
        // recolor (same art as the picker tiles, replacing the old colour chip).
        painter.text(
            Pos2::new(img.min.x + 2.0, img.max.y + 11.0),
            Align2::LEFT_CENTER,
            PREFIXES[cat].1.to_uppercase(),
            FontId::proportional(10.0),
            MUTED,
        );
        if let Some(sel) = selection {
            painter.text(
                Pos2::new(img.max.x - 2.0, img.max.y + 11.0),
                Align2::RIGHT_CENTER,
                selection_code(cat, sel),
                FontId::monospace(11.0),
                TEXT,
            );
            if let Some(stem) = &stem {
                let band = Rect::from_min_max(
                    Pos2::new(img.min.x, img.max.y + 19.0),
                    Pos2::new(img.max.x, img.max.y + 19.0 + w * 32.0 / 256.0),
                );
                if let Some(tex) = self.banner(ui.ctx(), stem, sel.color) {
                    painter.image(tex.id(), band, UV_RECT, Color32::WHITE);
                }
            }
        }
        // A small X in the corner resets this one category to the default.
        let mut x_used = false;
        if selection.is_some() {
            let x = Rect::from_min_max(
                pos2(img.max.x - 21.0, img.min.y + 5.0),
                pos2(img.max.x - 5.0, img.min.y + 21.0),
            );
            let xresp = ui.interact(x, ui.id().with(("reset-part", slot, cat)), Sense::click());
            painter.rect_filled(
                x,
                4.0,
                if xresp.hovered() {
                    Color32::from_rgb(0xb0, 0x45, 0x3c)
                } else {
                    Color32::from_rgba_unmultiplied(14, 17, 22, 185)
                },
            );
            paint_cross(
                painter,
                x,
                1.5_f32,
                if xresp.hovered() {
                    Color32::WHITE
                } else {
                    Color32::from_rgb(0xc4, 0xce, 0xda)
                },
            );
            x_used = xresp.clicked();
            if x_used {
                self.slots[slot][cat] = None;
                self.dirty = true;
                self.status_ok(&format!(
                    "Slot {} {} set back to its default - press Save to write the INI",
                    slot, PREFIXES[cat].1
                ));
            }
        }
        if resp.clicked() && !x_used && self.game_root.is_some() {
            self.picker = Some(Picker {
                slot,
                cat,
                query: String::new(),
                open: true,
                // Open with this slot's current recolor already on its tile.
                banner_colors: match (&stem, selection) {
                    (Some(stem), Some(sel)) => HashMap::from([(stem.clone(), sel.color)]),
                    _ => HashMap::new(),
                },
            });
        }
        resp.on_hover_ui(|ui| {
            match (selection, &stem) {
                (Some(sel), Some(stem)) => {
                    ui.label(selection_code(cat, sel));
                    ui.label(format!("{} part", category_label(stem)));
                    if let Some(alias) = self.names.get(stem) {
                        ui.label(alias.as_str());
                    }
                }
                _ => {
                    ui.label(format!("{}: default appearance", PREFIXES[cat].1));
                }
            }
            ui.label("click to change");
            if selection.is_some() {
                ui.label("or the corner cross resets this part");
            }
        });
    }

    pub fn show_bottom(&mut self, ctx: &egui::Context) {
        egui::TopBottomPanel::bottom("bottom")
            .frame(
                Frame::new()
                    .fill(BG)
                    .inner_margin(egui::Margin::symmetric(16, 8)),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new("PRESET").small().color(MUTED));
                    ui.add_sized(
                        [170.0, 22.0],
                        egui::TextEdit::singleline(&mut self.preset_name).hint_text("preset name"),
                    );
                    if ui.button("Save look").clicked() {
                        self.save_preset();
                    }
                    egui::ComboBox::from_id_salt("preset-load")
                        .selected_text(RichText::new("Load look").small())
                        .show_ui(ui, |ui| {
                            if self.presets.is_empty() {
                                ui.label(RichText::new("No saved looks yet").small().color(MUTED));
                                return;
                            }
                            for (name, look) in self.presets.clone() {
                                ui.horizontal(|ui| {
                                    if ui
                                        .selectable_label(
                                            false,
                                            RichText::new(name.as_str()).small(),
                                        )
                                        .clicked()
                                    {
                                        self.slots = look;
                                        self.dirty = true;
                                        self.status_ok(&format!("Loaded look '{}'", name));
                                    }
                                    if ui
                                        .button(RichText::new("×").small())
                                        .on_hover_text("Delete preset")
                                        .clicked()
                                    {
                                        self.presets.remove(&name);
                                        self.save_presets();
                                        self.status_ok(&format!("Deleted look '{}'", name));
                                    }
                                });
                            }
                        });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let names = format!("{}", self.names_path.display());
                        ui.label(
                            RichText::new(format!("names: {}", names))
                                .small()
                                .color(MUTED),
                        );
                        ui.add_space(14.0);
                        let dll = match self.dll_installed() {
                            Some(true) => "plugin: installed",
                            Some(false) => "plugin: MISSING - use Deploy plugin",
                            None => "plugin: game folder not set",
                        };
                        let col = if matches!(self.dll_installed(), Some(true)) {
                            Color32::from_rgb(0x80, 0xb5, 0x8a)
                        } else {
                            MUTED
                        };
                        ui.label(RichText::new(dll).small().color(col));
                    });
                });
            });
    }
}
