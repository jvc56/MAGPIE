//! Anagram Search (Game ▸ Anagram Search…, or its shortcut): lists
//! the words of a lexicon the letters typed spell (anagrams, or
//! subanagrams), each with its hooks, inner hooks and definition, in
//! alphabetical order. The search stays for the next time it opens.

use dioxus::prelude::*;
use magpie_client::types::{LookedUpWord, WordLookup};

use crate::state::{AppState, Dialog, Settings, PANEL_TEXT_SIZES};

/// Which words the letters are to spell.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum WordsMode {
    /// With all of them.
    #[default]
    Anagrams,
    /// With two or more of them.
    Subanagrams,
}

impl WordsMode {
    pub const ALL: [WordsMode; 2] = [WordsMode::Anagrams, WordsMode::Subanagrams];

    /// The mode as the engine's words request takes it.
    pub fn key(self) -> &'static str {
        match self {
            WordsMode::Anagrams => "anagrams",
            WordsMode::Subanagrams => "subanagrams",
        }
    }

    fn label(self) -> &'static str {
        match self {
            WordsMode::Anagrams => tr!("Anagrams"),
            // i18n: Words made from some of the letters, not all.
            WordsMode::Subanagrams => tr!("Subanagrams"),
        }
    }

    fn about(self) -> &'static str {
        match self {
            WordsMode::Anagrams => tr!("Words that use every letter"),
            WordsMode::Subanagrams => {
                tr!("Words that use two or more of the letters, longest first")
            }
        }
    }
}

/// Anagram Search's search: the letters typed, the lexicon (the game's
/// when none was picked), and which words.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct WordsSearch {
    pub text: String,
    pub lexicon: Option<String>,
    pub mode: WordsMode,
}

impl Settings {
    /// Sets Anagram Search's text size, kept within `PANEL_TEXT_SIZES`.
    pub fn set_anagram_text_size(&mut self, size: u32) {
        let (least, most) = PANEL_TEXT_SIZES;
        self.anagram_text_size = size.clamp(least, most);
    }

    /// Anagram Search's text a step (10%) larger or smaller, or back to
    /// 100% with a step of 0, as the panels' is.
    pub fn step_anagram_text(&mut self, step: i32) {
        let size = match step.signum() {
            0 => 100,
            sign => (self.anagram_text_size as i32 + sign * 10).max(0) as u32,
        };
        self.set_anagram_text_size(size);
    }
}

/// The letters typed as the engine reads them: upper case, spaces left
/// out, and `.` a blank as `?` is.
pub fn letters_to_look_up(text: &str) -> String {
    text.chars()
        .filter(|letter| !letter.is_whitespace())
        .map(|letter| if letter == '.' { '?' } else { letter })
        .flat_map(char::to_uppercase)
        .collect()
}

/// The words in the groups they are listed in, each in the engine's
/// alphabetical order: one group, or for subanagrams a group a length,
/// longest first, with its length.
pub fn word_groups(words: &[LookedUpWord], mode: WordsMode) -> Vec<(usize, Vec<LookedUpWord>)> {
    let mut groups: Vec<(usize, Vec<LookedUpWord>)> = Vec::new();
    for word in words {
        let length = if mode == WordsMode::Subanagrams {
            word.length
        } else {
            0
        };
        match groups.iter_mut().find(|(group, _)| *group == length) {
            Some((_, members)) => members.push(word.clone()),
            None => groups.push((length, vec![word.clone()])),
        }
    }
    groups.sort_by_key(|group| std::cmp::Reverse(group.0));
    groups
}

/// A word's definition in the lexicon's definitions, if they have it.
fn definition_of(lexicon: &str, word: &str) -> Option<String> {
    crate::definitions::definitions(lexicon)?
        .get(&word.to_uppercase())
        .cloned()
}

/// A word, with each letter a blank stands for (lower case in `word`)
/// shown in upper case and marked to be coloured.
fn spelled(word: &str) -> Element {
    rsx! {
        for (letter_idx, letter) in word.chars().enumerate() {
            if letter.is_lowercase() {
                span { key: "{letter_idx}", class: "words-blank", "{letter.to_uppercase()}" }
            } else {
                span { key: "{letter_idx}", "{letter}" }
            }
        }
    }
}

/// While Anagram Search is open, reports the steps the text-size
/// shortcuts (`textLarger` 1, `textSmaller` -1, `textNormal` 0, with the
/// keys Help ▸ Keyboard shortcuts gives them) take, wherever the focus is
/// on the page: the app's shortcuts don't act while a dialog is open.
const TEXT_SIZE_KEYS: &str = r#"
    if (window.magpieAnagramKeys) {
        window.removeEventListener("keydown", window.magpieAnagramKeys, true);
    }
    const steps = { textLarger: 1, textSmaller: -1, textNormal: 0 };
    window.magpieAnagramKeys = (event) => {
        if (!document.querySelector(".words-window")) return;
        const action = (window.magpieShortcutKeys || {})[shortcutKey(event)];
        if (!(action in steps)) return;
        event.preventDefault();
        event.stopPropagation();
        dioxus.send(steps[action]);
    };
    window.addEventListener("keydown", window.magpieAnagramKeys, true);
    await new Promise(() => {});
"#;

/// Stops reporting the text-size keys, Anagram Search closed.
const FORGET_TEXT_SIZE_KEYS: &str = r#"
    if (window.magpieAnagramKeys) {
        window.removeEventListener("keydown", window.magpieAnagramKeys, true);
        window.magpieAnagramKeys = null;
    }
"#;

#[component]
pub fn WordsDialog() -> Element {
    let state = use_context::<AppState>();
    let mut search = state.words_search;
    let mut dialog = state.dialog;
    let mut settings = state.settings;
    let current = search.read().clone();
    // The words' and the box's sizes are in units of this (main.css).
    let scale = format!(
        "--words-scale: {};",
        f64::from(settings.read().anagram_text_size) / 100.0
    );
    let lexicon = current
        .lexicon
        .clone()
        .unwrap_or_else(|| state.game_lexicon());
    let mut lexica: Vec<String> = state
        .lexica
        .read()
        .iter()
        .map(|known| known.name.clone())
        .collect();
    if !lexica.contains(&lexicon) {
        lexica.insert(0, lexicon.clone());
    }
    let query = use_memo(move || {
        let search = search.read();
        (
            letters_to_look_up(&search.text),
            search
                .lexicon
                .clone()
                .unwrap_or_else(|| state.game_lexicon()),
            search.mode,
        )
    });
    let lookup = use_resource(move || {
        let (letters, lexicon, mode) = query();
        let engine = state.engine.read().clone();
        async move {
            if letters.is_empty() {
                return None;
            }
            let Some(engine) = engine else {
                return Some(Err(tr!("The engine is starting.").to_string()));
            };
            Some(
                engine
                    .words(&lexicon, &letters, mode.key())
                    .await
                    .map_err(|error| error.to_string()),
            )
        }
    });
    // The text-size keys, read on the whole page (shortcuts.js's
    // shortcutKey reads a key press as the keymap writes keys).
    use_hook(move || {
        spawn(async move {
            let mut keys = document::eval(&format!(
                "{}\n{TEXT_SIZE_KEYS}",
                include_str!("../assets/shortcuts.js")
            ));
            while let Ok(step) = keys.recv::<i32>().await {
                settings.write().step_anagram_text(step);
            }
        });
    });
    use_drop(|| {
        document::eval(FORGET_TEXT_SIZE_KEYS);
    });
    let found: Option<Result<WordLookup, String>> = lookup.read().clone().flatten();
    let has_definitions = crate::definitions::has_definitions(&lexicon);
    // The box isn't bound to the search, so a render while letters are
    // typed can't put back the text it had: a word clicked is written in.
    let mut pick = move |word: String| {
        let word = word.to_uppercase();
        let text = serde_json::to_string(&word).unwrap_or_default();
        document::eval(&format!(
            "const box = document.querySelector('.words-input'); if (box) {{ box.value = {text}; box.focus(); }}"
        ));
        search.write().text = word;
    };
    rsx! {
        div {
            class: "words-window",
            style: "{scale}",
            h2 { {tr!("Anagram Search")} }
            div { class: "words-controls",
                input {
                    class: "words-input grow",
                    "aria-label": tr!("Letters"),
                    spellcheck: "false",
                    autocomplete: "off",
                    initial_value: "{current.text}",
                    onmounted: crate::components::dialogs::focus_after_dialog,
                    oninput: move |event| search.write().text = event.value(),
                }
                select {
                    "aria-label": tr!("Lexicon"),
                    title: tr!("The lexicon to look the words up in"),
                    onchange: move |event| {
                        let picked = event.value();
                        let game = state.game_lexicon();
                        search.write().lexicon = (picked != game).then_some(picked);
                    },
                    for name in lexica {
                        option { key: "{name}", value: "{name}", selected: name == lexicon, "{name}" }
                    }
                }
            }
            div { class: "segmented words-modes", role: "radiogroup", "aria-label": tr!("Which words"),
                for mode in WordsMode::ALL {
                    button {
                        key: "{mode.key()}",
                        r#type: "button",
                        role: "radio",
                        class: if current.mode == mode { "active" } else { "" },
                        "aria-checked": current.mode == mode,
                        title: mode.about(),
                        onclick: move |_| search.write().mode = mode,
                        "{mode.label()}"
                    }
                }
            }
            div { class: "words-results",
                match found {
                    None => rsx! {},
                    Some(Err(error)) => rsx! { p { class: "notice", "{error}" } },
                    Some(Ok(lookup)) => rsx! {
                        WordList {
                            lookup: lookup.clone(),
                            mode: current.mode,
                            lexicon: lexicon.clone(),
                            onpick: move |word: String| pick(word),
                        }
                    },
                }
            }
            div { class: "words-footer",
                if has_definitions {
                    span {}
                } else {
                    p { class: "muted small",
                        {tr!("No definitions for {lexicon}.", lexicon)}
                        " "
                        button {
                            class: "link",
                            r#type: "button",
                            onclick: move |_| dialog.set(Some(Dialog::Settings(crate::state::SettingsSection::Lexicons))),
                            // i18n: Lexicons is a section of Settings.
                            {tr!("Add them in Lexicons")}
                        }
                    }
                }
                button { onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
            }
        }
    }
}

/// The words the letters spell, a row each, the words in a column down the
/// middle: front hooks to their left, and to their right the back hooks
/// and the definition.
#[component]
fn WordList(
    lookup: WordLookup,
    mode: WordsMode,
    lexicon: String,
    onpick: EventHandler<String>,
) -> Element {
    let count = lookup.words.len();
    let groups = word_groups(&lookup.words, mode);
    if count == 0 {
        return rsx! {
            p { class: "muted words-hint", {tr!("No words found")} }
        };
    }
    let summary = if lookup.truncated && count > 1 {
        trn!(
            "The first {n} word; there are more.",
            "The first {n} words; there are more.",
            count
        )
    } else {
        trn!("{n} word", "{n} words", count)
    };
    rsx! {
    p { class: "muted small words-count", "{summary}" }
    div { class: "words-list", role: "list",
            for (length, members) in groups {
                if length > 0 {
                    div { key: "heading-{length}", class: "words-group",
                        // i18n: A heading over the words of a length: {n} letters, {words} how many words.
                        {trn!("{n} letter ({words})", "{n} letters ({words})", length, words = crate::i18n::count(members.len() as u64))}
                    }
                }
                for word in members {
                    {
                        let definition = definition_of(&lexicon, &word.word);
                        let front = word.front_hooks.concat();
                        let back = word.back_hooks.concat();
                        let picked = word.word.clone();
                        rsx! {
                            div { key: "{word.word}", class: "words-row", role: "listitem",
                                span { class: "words-hooks front mono", "{front}" }
                                span { class: "words-word mono",
                                    span { class: if word.inner_front { "words-inner on" } else { "words-inner" }, "·" }
                                    button {
                                        class: "link words-pick",
                                        r#type: "button",
                                        title: tr!("Look up {word}", word = picked),
                                        onclick: move |_| onpick.call(picked.clone()),
                                        {spelled(&word.word)}
                                    }
                                    span { class: if word.inner_back { "words-inner on" } else { "words-inner" }, "·" }
                                }
                                span { class: "words-after",
                                    span { class: "words-hooks back mono", "{back}" }
                                    span {
                                        class: "words-definition",
                                        if let Some(definition) = definition.clone() { "{definition}" }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{letters_to_look_up, word_groups, WordsMode};
    use crate::state::Settings;
    use magpie_client::types::LookedUpWord;

    fn word(text: &str) -> LookedUpWord {
        LookedUpWord {
            word: text.to_string(),
            length: text.chars().count(),
            ..Default::default()
        }
    }

    #[test]
    fn letters_are_read_as_the_engine_takes_them() {
        assert_eq!(letters_to_look_up(" retains "), "RETAINS");
        assert_eq!(letters_to_look_up("qi."), "QI?");
        assert_eq!(letters_to_look_up("a?b"), "A?B");
    }

    #[test]
    fn subanagrams_group_by_length_longest_first() {
        let words = [word("ACT"), word("AT"), word("CAT"), word("TA")];
        let groups = word_groups(&words, WordsMode::Subanagrams);
        let lengths: Vec<usize> = groups.iter().map(|(length, _)| *length).collect();
        assert_eq!(lengths, [3, 2]);
        let threes: Vec<&str> = groups[0].1.iter().map(|word| word.word.as_str()).collect();
        assert_eq!(threes, ["ACT", "CAT"]);
        let anagrams = word_groups(&words, WordsMode::Anagrams);
        assert_eq!(anagrams.len(), 1);
        assert_eq!(anagrams[0].0, 0);
    }

    #[test]
    fn the_text_size_steps_within_its_range() {
        let mut settings = Settings::default();
        settings.step_anagram_text(1);
        assert_eq!(settings.anagram_text_size, 110);
        settings.step_anagram_text(0);
        assert_eq!(settings.anagram_text_size, 100);
        for _ in 0..40 {
            settings.step_anagram_text(-1);
        }
        assert_eq!(settings.anagram_text_size, super::PANEL_TEXT_SIZES.0);
    }
}
