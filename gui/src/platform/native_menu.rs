//! The app's menus in the macOS menu bar (menus.rs says what they hold),
//! through muda, which Dioxus desktop builds on. The window's own menus
//! (components/toolbar.rs) are left out there.
//!
//! A key that is a shortcut reaches the page first: assets/shortcuts.js
//! carries it out and prevents its default, and WebKit then never offers
//! it to the menu bar, so an item's key and the page's shortcut never both
//! act. A key the page leaves alone (⌘C in a text box) goes on to the menu
//! bar, whose Edit menu carries it out.

use crate::menus::{MenuRole, NativeEntry, NativeMenu, StandardItem};
use dioxus::desktop::muda::{
    accelerator::Accelerator, CheckMenuItem, IsMenuItem, Menu, MenuItem, PredefinedMenuItem,
    Submenu,
};
use std::cell::{Cell, RefCell};
use std::collections::HashMap;

/// The menu bar set up, what it shows, and the app's items in it by id.
struct Built {
    _menu: Menu,
    menus: Vec<NativeMenu>,
    items: HashMap<String, BuiltItem>,
}

/// One of the app's items, which can be enabled, disabled or checked in
/// place.
enum BuiltItem {
    Plain(MenuItem),
    Checked(CheckMenuItem),
}

thread_local! {
    // The menu bar lives on the main thread, which runs the app.
    static BUILT: RefCell<Option<Built>> = const { RefCell::new(None) };
}

/// Shows `menus` in the menu bar: the first time, and again whenever they
/// change. Items enabled, disabled, checked or unchecked change in place;
/// anything else (a label, a key, an item more or less) sets the menu bar
/// up anew.
pub fn sync(menus: &[NativeMenu]) {
    BUILT.with(|built| {
        let mut built = built.borrow_mut();
        if let Some(current) = built.as_mut() {
            if current.menus == menus {
                return;
            }
            if shape(&current.menus) == shape(menus) {
                for menu in menus {
                    update(&current.items, &menu.entries);
                }
                current.menus = menus.to_vec();
                return;
            }
        }
        *built = Some(build(menus));
    });
}

/// Calls `handler` with the id of each of the app's items chosen.
pub fn use_events(mut handler: impl FnMut(&str) + 'static) {
    dioxus::desktop::use_wry_event_handler(|_, target| {
        use dioxus::desktop::tao::platform::macos::EventLoopWindowTargetExtMacOS;
        if HIDE_ASKED.with(|asked| asked.replace(false)) {
            target.hide_application();
        }
    });
    dioxus::desktop::use_muda_event_handler(move |event| {
        // muda checks or unchecks a checked item as it is chosen; it shows
        // what the app's state says, once the item has acted.
        restore_checks();
        handler(&event.id().0);
    });
}

/// Window ▸ Minimize.
pub fn minimize() {
    dioxus::desktop::window().set_minimized(true);
}

thread_local! {
    // Hide MAGPIEdx chosen, for the event loop to carry out.
    static HIDE_ASKED: Cell<bool> = const { Cell::new(false) };
}

/// MAGPIEdx ▸ Hide MAGPIEdx. Only the event loop can hide the app, so the
/// next event it hands the app does (`use_events`); a menu item's choice
/// comes in one, and others follow it at once.
pub fn hide() {
    HIDE_ASKED.with(|asked| asked.set(true));
}

/// `menus` without what changes in place.
fn shape(menus: &[NativeMenu]) -> Vec<NativeMenu> {
    fn strip(entries: &[NativeEntry]) -> Vec<NativeEntry> {
        entries
            .iter()
            .map(|entry| match entry {
                NativeEntry::Item {
                    id,
                    label,
                    key,
                    checked,
                    ..
                } => NativeEntry::Item {
                    id: id.clone(),
                    label: label.clone(),
                    key: key.clone(),
                    enabled: true,
                    checked: checked.map(|_| false),
                },
                NativeEntry::Sub {
                    label,
                    entries: inner,
                } => NativeEntry::Sub {
                    label: label.clone(),
                    entries: strip(inner),
                },
                other => other.clone(),
            })
            .collect()
    }
    menus
        .iter()
        .map(|menu| NativeMenu {
            title: menu.title,
            role: menu.role,
            entries: strip(&menu.entries),
        })
        .collect()
}

/// Enables, disables, checks and unchecks the items as `entries` say.
fn update(items: &HashMap<String, BuiltItem>, entries: &[NativeEntry]) {
    for entry in entries {
        match entry {
            NativeEntry::Item {
                id,
                enabled,
                checked,
                ..
            } => match items.get(id) {
                Some(BuiltItem::Plain(item)) => item.set_enabled(*enabled),
                Some(BuiltItem::Checked(item)) => {
                    item.set_enabled(*enabled);
                    item.set_checked(checked.unwrap_or(false));
                }
                None => {}
            },
            NativeEntry::Sub { entries, .. } => update(items, entries),
            _ => {}
        }
    }
}

/// Puts the check marks back as the menus last shown say.
fn restore_checks() {
    BUILT.with(|built| {
        if let Some(built) = built.borrow().as_ref() {
            for menu in &built.menus {
                update(&built.items, &menu.entries);
            }
        }
    });
}

/// Sets up the menu bar.
fn build(menus: &[NativeMenu]) -> Built {
    let bar = Menu::new();
    let mut items = HashMap::new();
    for menu in menus {
        let submenu = Submenu::new(menu.title, true);
        append(&submenu, &menu.entries, &mut items);
        let _ = bar.append(&submenu);
        match menu.role {
            MenuRole::Window => submenu.set_as_windows_menu_for_nsapp(),
            MenuRole::Help => submenu.set_as_help_menu_for_nsapp(),
            MenuRole::App | MenuRole::Plain => {}
        }
    }
    bar.init_for_nsapp();
    Built {
        _menu: bar,
        menus: menus.to_vec(),
        items,
    }
}

fn append(submenu: &Submenu, entries: &[NativeEntry], items: &mut HashMap<String, BuiltItem>) {
    for entry in entries {
        let _ = match entry {
            NativeEntry::Item {
                id,
                label,
                key,
                enabled,
                checked,
            } => {
                let accelerator = key.as_deref().and_then(accelerator);
                match checked {
                    Some(checked) => {
                        let item = CheckMenuItem::with_id(
                            id.as_str(),
                            label,
                            *enabled,
                            *checked,
                            accelerator,
                        );
                        let appended = submenu.append(&item);
                        items.insert(id.clone(), BuiltItem::Checked(item));
                        appended
                    }
                    None => {
                        let item = MenuItem::with_id(id.as_str(), label, *enabled, accelerator);
                        let appended = submenu.append(&item);
                        items.insert(id.clone(), BuiltItem::Plain(item));
                        appended
                    }
                }
            }
            NativeEntry::Sub {
                label,
                entries: inner,
            } => {
                let list = Submenu::new(label, true);
                append(&list, inner, items);
                submenu.append(&list)
            }
            NativeEntry::Separator => submenu.append(&PredefinedMenuItem::separator()),
            NativeEntry::Standard(standard) => submenu.append(standard_item(*standard).as_ref()),
        };
    }
}

/// One of the system's own items, which it carries out itself.
fn standard_item(standard: StandardItem) -> Box<dyn IsMenuItem> {
    Box::new(match standard {
        StandardItem::Services => {
            PredefinedMenuItem::services(Some(trc!("macOS menu bar", "Services")))
        }
        StandardItem::HideOthers => {
            PredefinedMenuItem::hide_others(Some(trc!("macOS menu bar", "Hide Others")))
        }
        StandardItem::ShowAll => {
            PredefinedMenuItem::show_all(Some(trc!("macOS menu bar", "Show All")))
        }
        StandardItem::Undo => PredefinedMenuItem::undo(Some(trc!("macOS menu bar", "Undo"))),
        StandardItem::Redo => PredefinedMenuItem::redo(Some(trc!("macOS menu bar", "Redo"))),
        StandardItem::Cut => PredefinedMenuItem::cut(Some(trc!("macOS menu bar", "Cut"))),
        StandardItem::Copy => PredefinedMenuItem::copy(Some(trc!("macOS menu bar", "Copy"))),
        StandardItem::Paste => PredefinedMenuItem::paste(Some(trc!("macOS menu bar", "Paste"))),
        StandardItem::SelectAll => {
            PredefinedMenuItem::select_all(Some(trc!("macOS menu bar", "Select All")))
        }
        StandardItem::Zoom => PredefinedMenuItem::maximize(Some(trc!("macOS menu bar", "Zoom"))),
        StandardItem::BringAllToFront => PredefinedMenuItem::bring_all_to_front(Some(trc!(
            "macOS menu bar",
            "Bring All to Front"
        ))),
    })
}

/// A key as shortcuts.rs writes it ("ctrl+shift+n") as the menu bar shows
/// it (⇧⌘N): Ctrl is ⌘ on a Mac, as for the page, and Control ⌃. `None` for a key a menu
/// item can't show (Home, End, Tab, Enter), which the page alone handles.
fn accelerator(key: &str) -> Option<Accelerator> {
    let (mods, main) = key.rsplit_once('+').unwrap_or(("", key));
    let mut written = String::new();
    for part in mods.split('+').filter(|part| !part.is_empty()) {
        written.push_str(match part {
            "ctrl" => "CmdOrCtrl+",
            "control" => "Ctrl+",
            "alt" => "Alt+",
            "shift" => "Shift+",
            _ => return None,
        });
    }
    let shown = match main.as_bytes() {
        [one] => one.is_ascii_alphanumeric() || b",-./;'=[]\\`".contains(one),
        [b'f', digits @ ..] => !digits.is_empty() && digits.iter().all(u8::is_ascii_digit),
        _ => false,
    };
    if !shown {
        return None;
    }
    written.push_str(main);
    written.parse().ok()
}
