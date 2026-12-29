//! Help ▸ Using MAGPIEdx: the user guide, USING_MAGPIEDX.md, rendered in
//! the app, with its sections listed beside it to go to.

use crate::i18n::{translate_in, Language};
use crate::state::AppState;
use dioxus::prelude::*;
use pulldown_cmark::{html, CowStr, Event, HeadingLevel, Options, Parser, Tag, TagEnd};

/// The guide, built into the app.
const GUIDE: &str = include_str!("../../USING_MAGPIEDX.md");

/// The guide in the other languages the app speaks (i18n.rs), each
/// USING_MAGPIEDX.<code>.md: the same parts and sections as the English,
/// in the same order, its links naming its own headings. A language
/// without one reads the English.
const GUIDES: [(Language, &str); 5] = [
    (Language::German, include_str!("../../USING_MAGPIEDX.de.md")),
    (Language::French, include_str!("../../USING_MAGPIEDX.fr.md")),
    (
        Language::Catalan,
        include_str!("../../USING_MAGPIEDX.ca.md"),
    ),
    (Language::Polish, include_str!("../../USING_MAGPIEDX.pl.md")),
    (Language::Dutch, include_str!("../../USING_MAGPIEDX.nl.md")),
];

/// The guide in `language`, or else in English.
fn guide_in(language: Language) -> &'static str {
    GUIDES
        .iter()
        .find(|(each, _)| *each == language)
        .map_or(GUIDE, |(_, guide)| guide)
}

/// The markers around a passage of the guide for a Mac alone, and for
/// Windows and Linux (and the web) alone. GitHub hides them, showing both
/// passages, each saying which it is for; the app shows the one for where
/// it runs.
const PLATFORM_PASSAGES: [(&str, &str, bool); 2] = [
    ("<!--mac-->", "<!--/mac-->", true),
    ("<!--not-mac-->", "<!--/not-mac-->", false),
];

/// The window menus' items (MAGPIEdx ▸ New game…, Help ▸ Keyboard
/// shortcuts), each with the menu the Mac's menu bar has it in (menus.rs):
/// the menu bar may also word it otherwise. A guide in another language
/// names them as the window's menus do there, and the Mac's menu bar as it
/// does (Ablage ▸ GCG sichern, for MAGPIEdx ▸ GCG speichern).
const MAC_MENUS: [(&str, &str, &str); 18] = [
    ("MAGPIEdx", "About MAGPIE", "MAGPIEdx"),
    ("MAGPIEdx", "Check for updates…", "MAGPIEdx"),
    ("MAGPIEdx", "Lexicons…", "MAGPIEdx"),
    ("MAGPIEdx", "Board layouts…", "MAGPIEdx"),
    ("MAGPIEdx", "Reset…", "MAGPIEdx"),
    ("MAGPIEdx", "New game…", "File"),
    ("MAGPIEdx", "Open GCG…", "File"),
    ("MAGPIEdx", "Follow Woogles game…", "File"),
    ("MAGPIEdx", "Save GCG", "File"),
    ("MAGPIEdx", "Share…", "File"),
    ("MAGPIEdx", "Streaming mode…", "File"),
    ("MAGPIEdx", "Contribute to birdtest…", "File"),
    ("MAGPIEdx", "Analyze…", "File"),
    ("MAGPIEdx", n!("Reopen summary"), "File"),
    ("MAGPIEdx", "Anagram Search…", "View"),
    ("MAGPIEdx", "Zen mode", "View"),
    ("Help", "Using MAGPIEdx", "Help"),
    ("Help", "Keyboard shortcuts", "Help"),
];

/// The context of the Mac's menu bar's text (menus.rs).
const MAC_MENU_BAR: &str = "macOS menu bar";

/// `markdown` without its comments, which are notes to whoever edits the
/// guide: render_guide shows raw HTML as text, so one left in is read.
fn without_comments(markdown: &str) -> String {
    let mut kept = String::with_capacity(markdown.len());
    let mut rest = markdown;
    while let Some(start) = rest.find("<!--") {
        kept.push_str(&rest[..start]);
        rest = rest[start..]
            .split_once("-->")
            .map_or("", |(_, after)| after);
    }
    kept.push_str(rest);
    kept
}

/// The guide as it reads where it runs (`mac` or not): the other
/// platform's passages left out, and on a Mac its keys, written as on
/// Windows (Ctrl+S), as a Mac writes them (⌘S), and its menu items where
/// the menu bar has them (File ▸ New game…).
pub fn guide_for_platform(markdown: &str, mac: bool) -> String {
    guide_for_platform_in(crate::i18n::language(), markdown, mac)
}

/// `guide_for_platform`, its Mac menu items in `language`.
fn guide_for_platform_in(language: Language, markdown: &str, mac: bool) -> String {
    let mut text = markdown.to_string();
    for (open, close, for_mac) in PLATFORM_PASSAGES {
        let mut kept = String::with_capacity(text.len());
        let mut rest = text.as_str();
        while let Some(start) = rest.find(open) {
            kept.push_str(&rest[..start]);
            let inside = &rest[start + open.len()..];
            let end = inside.find(close).unwrap_or(inside.len());
            if for_mac == mac {
                kept.push_str(&inside[..end]);
            }
            rest = inside.get(end + close.len()..).unwrap_or("");
        }
        kept.push_str(rest);
        text = kept;
    }
    text = without_comments(&text);
    if mac {
        for (window_menu, item, menu) in MAC_MENUS {
            let window_menu = match window_menu {
                "MAGPIEdx" => window_menu,
                // The window menus' own name for it (components/toolbar.rs).
                other => translate_in(language, Some("menu"), other),
            };
            let written = translate_in(language, None, item);
            let menu = translate_in(language, Some(MAC_MENU_BAR), menu);
            // The window menu's words where the menu bar's own have none.
            let mac_item = match translate_in(language, Some(MAC_MENU_BAR), item) {
                same if same == item => written,
                own => own,
            };
            // A path may break its line after ▸.
            for gap in [" ", "\n"] {
                text = text.replace(
                    &format!("{window_menu} ▸{gap}{written}"),
                    &format!("{menu} ▸{gap}{mac_item}"),
                );
            }
        }
        crate::shortcuts::mac_text(&text)
    } else {
        // Strg+S in German.
        crate::shortcuts::windows_text(&text)
    }
}

/// What the guide's headings' ids start with, so none is an id the app
/// has elsewhere.
const ID_PREFIX: &str = "guide-";

/// A heading in the contents list: its level (2 for a part, 3 for a
/// section), its text and its id, and the text under it to the next such
/// heading (its own included), lower case, which a search looks in.
#[derive(Clone, Debug, PartialEq)]
pub struct GuideHeading {
    pub level: u8,
    pub text: String,
    pub id: String,
    pub body: String,
}

/// The guide as HTML, and its parts' and sections' headings.
#[derive(Clone, Debug, PartialEq)]
pub struct RenderedGuide {
    pub html: String,
    pub headings: Vec<GuideHeading>,
}

/// A heading's anchor as GitHub makes it, which the guide's own links use:
/// lower case, spaces as hyphens, other punctuation dropped, and a repeat
/// numbered (-1, -2, ...).
fn slug(text: &str, used: &mut Vec<String>) -> String {
    let base: String = text
        .trim()
        .to_lowercase()
        .chars()
        .filter_map(|letter| match letter {
            ' ' => Some('-'),
            '-' | '_' => Some(letter),
            _ if letter.is_alphanumeric() => Some(letter),
            _ => None,
        })
        .collect();
    let mut anchor = base.clone();
    let mut repeat = 0;
    while used.contains(&anchor) {
        repeat += 1;
        anchor = format!("{base}-{repeat}");
    }
    used.push(anchor.clone());
    anchor
}

/// Renders `markdown` (tables included) to HTML: each heading given the id
/// its links name, the links within it pointed at those ids, and links
/// elsewhere opened outside the app.
pub fn render_guide(markdown: &str) -> RenderedGuide {
    let events: Vec<Event> = Parser::new_ext(markdown, Options::ENABLE_TABLES).collect();
    let mut used = Vec::new();
    let mut headings = Vec::new();
    let mut out = Vec::with_capacity(events.len());
    let mut index = 0;
    while index < events.len() {
        match &events[index] {
            Event::Start(Tag::Heading {
                level,
                classes,
                attrs,
                ..
            }) => {
                // The heading's text: what it holds up to its end.
                let text: String = events[index + 1..]
                    .iter()
                    .take_while(|event| !matches!(event, Event::End(TagEnd::Heading(_))))
                    .filter_map(|event| match event {
                        Event::Text(text) | Event::Code(text) => Some(text.as_ref()),
                        _ => None,
                    })
                    .collect();
                let anchor = slug(&text, &mut used);
                let id = format!("{ID_PREFIX}{anchor}");
                let level_number = match level {
                    HeadingLevel::H1 => 1,
                    HeadingLevel::H2 => 2,
                    HeadingLevel::H3 => 3,
                    HeadingLevel::H4 => 4,
                    HeadingLevel::H5 => 5,
                    HeadingLevel::H6 => 6,
                };
                if matches!(level_number, 2 | 3) {
                    headings.push(GuideHeading {
                        level: level_number,
                        text: text.clone(),
                        id: id.clone(),
                        body: String::new(),
                    });
                }
                out.push(Event::Start(Tag::Heading {
                    level: *level,
                    id: Some(CowStr::from(id)),
                    classes: classes.clone(),
                    attrs: attrs.clone(),
                }));
            }
            Event::Start(Tag::Link {
                link_type,
                dest_url,
                title,
                id,
            }) => {
                let dest_url = match dest_url.strip_prefix('#') {
                    Some(anchor) => CowStr::from(format!("#{ID_PREFIX}{anchor}")),
                    None => dest_url.clone(),
                };
                out.push(Event::Start(Tag::Link {
                    link_type: *link_type,
                    dest_url,
                    title: title.clone(),
                    id: id.clone(),
                }));
            }
            // The guide is text the app ships: no raw HTML in it.
            Event::Html(text) | Event::InlineHtml(text) => out.push(Event::Text(text.clone())),
            event => out.push(event.clone()),
        }
        // The section's text, as the page shows it, for a search: words
        // apart at line breaks and between blocks.
        if let Some(heading) = headings.last_mut() {
            match &events[index] {
                Event::Text(text) | Event::Code(text) => {
                    heading.body.push_str(&text.to_lowercase())
                }
                Event::SoftBreak | Event::HardBreak | Event::End(_) => heading.body.push(' '),
                _ => {}
            }
        }
        index += 1;
    }
    let mut rendered = String::new();
    html::push_html(&mut rendered, out.into_iter());
    // A link within the guide scrolls to its heading, rather than
    // navigating the app's window.
    let rendered = rendered.replace(
        "<a href=\"#",
        &format!("<a onclick=\"{GO_TO_LINK}\" href=\"#"),
    );
    // Links out of the guide open in the browser, not in the app's window.
    let rendered = rendered.replace(
        "<a href=\"http",
        "<a target=\"_blank\" rel=\"noopener\" href=\"http",
    );
    RenderedGuide {
        html: rendered,
        headings,
    }
}

/// The words of a search, lower case.
pub fn search_words(query: &str) -> Vec<String> {
    query.split_whitespace().map(str::to_lowercase).collect()
}

/// How many times `words` occur in `text` (lower case), counted as the
/// page marks them (MARK_HITS_JS): from the left, the first word found at
/// each place, and on past it.
pub fn hit_count(text: &str, words: &[String]) -> usize {
    let mut count = 0;
    let mut rest = text;
    while !rest.is_empty() {
        match words
            .iter()
            .find(|word| !word.is_empty() && rest.starts_with(word.as_str()))
        {
            Some(word) => {
                count += 1;
                rest = &rest[word.len()..];
            }
            None => {
                let step = rest.chars().next().map_or(1, char::len_utf8);
                rest = &rest[step..];
            }
        }
    }
    count
}

/// A heading the contents list shows for a search: the sections holding
/// every word, with how many times the words occur in each, and the parts
/// they are under. `hits` is 0 for a part shown only for its sections.
#[derive(Clone, Debug, PartialEq)]
pub struct SearchedHeading {
    pub heading: GuideHeading,
    pub hits: usize,
}

/// The headings a search for `words` finds, in the guide's order; with no
/// words, every heading.
pub fn search_headings(headings: &[GuideHeading], words: &[String]) -> Vec<SearchedHeading> {
    let found = |heading: &GuideHeading| {
        words
            .iter()
            .all(|word| heading.body.contains(word.as_str()))
    };
    let mut shown = Vec::new();
    for (index, heading) in headings.iter().enumerate() {
        let hits = if words.is_empty() || !found(heading) {
            0
        } else {
            hit_count(&heading.body, words)
        };
        let keep = words.is_empty()
            || hits > 0
            // A part, for a section of its that holds them.
            || (heading.level == 2
                && headings[index + 1..]
                    .iter()
                    .take_while(|next| next.level > 2)
                    .any(found));
        if keep {
            shown.push(SearchedHeading {
                heading: heading.clone(),
                hits,
            });
        }
    }
    shown
}

/// Marks the words searched (WORDS) in the guide's text, in the sections
/// that hold them all (IDS), and sends back how many it marked; the first
/// is shown. With no words, takes the marks away.
const MARK_HITS_JS: &str = r#"
const article = document.querySelector(".guide-text");
let count = 0;
if (article) {
  for (const mark of article.querySelectorAll("mark.guide-hit")) {
    mark.replaceWith(document.createTextNode(mark.textContent));
  }
  article.normalize();
  const words = WORDS;
  const ids = new Set(IDS);
  if (words.length) {
    const escaped = words.map((word) => word.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"));
    const pattern = new RegExp(escaped.join("|"), "gi");
    let section = null;
    for (const block of Array.from(article.children)) {
      if (/^H[23]$/.test(block.tagName)) {
        section = block.id;
      }
      if (!ids.has(section)) {
        continue;
      }
      const walker = document.createTreeWalker(block, NodeFilter.SHOW_TEXT);
      const nodes = [];
      while (walker.nextNode()) {
        nodes.push(walker.currentNode);
      }
      for (const node of nodes) {
        const text = node.nodeValue;
        pattern.lastIndex = 0;
        if (!pattern.test(text)) {
          continue;
        }
        pattern.lastIndex = 0;
        const parts = document.createDocumentFragment();
        let last = 0;
        let found;
        while ((found = pattern.exec(text))) {
          parts.append(text.slice(last, found.index));
          const mark = document.createElement("mark");
          mark.className = "guide-hit";
          mark.textContent = found[0];
          parts.append(mark);
          last = found.index + found[0].length;
          count += 1;
        }
        parts.append(text.slice(last));
        node.replaceWith(parts);
      }
    }
    const first = article.querySelector("mark.guide-hit");
    if (first) {
      first.classList.add("current");
      first.scrollIntoView({ block: "center" });
    }
  }
}
dioxus.send(count);
"#;

/// Shows the guide's mark number INDEX (from 0) as the current one.
const SHOW_HIT_JS: &str = r#"
const marks = document.querySelectorAll(".guide-text mark.guide-hit");
for (const mark of marks) {
  mark.classList.remove("current");
}
const mark = marks[INDEX];
if (mark) {
  mark.classList.add("current");
  mark.scrollIntoView({ block: "center" });
}
"#;

/// Scrolls the guide to the heading with `id`.
fn go_to(id: &str) {
    let script = format!(
        "document.getElementById({})?.scrollIntoView({{block: 'start'}});",
        serde_json::to_string(id).unwrap_or_default()
    );
    document::eval(&script);
}

/// Help ▸ Using MAGPIEdx: the guide, with its sections listed beside it.
#[component]
pub fn GuideDialog() -> Element {
    let state = use_context::<AppState>();
    let mut dialog = state.dialog;
    let guide = use_hook(|| {
        render_guide(&guide_for_platform(
            guide_in(crate::i18n::language()),
            crate::platform::MAC,
        ))
    });
    let html = guide.html.clone();
    // The search: what is typed, how many places in the text it marked,
    // and which of them is shown.
    let mut query = use_signal(String::new);
    let mut hits = use_signal(|| 0usize);
    let mut current = use_signal(|| 0usize);
    let words = search_words(&query.read());
    let searching = !words.is_empty();
    let shown = search_headings(&guide.headings, &words);
    // Marks the words in the sections that hold them all, after each
    // change to the search.
    let marked_headings = guide.headings.clone();
    use_effect(move || {
        let typed = query.read().clone();
        let words = search_words(&typed);
        let ids: Vec<String> = search_headings(&marked_headings, &words)
            .into_iter()
            .filter(|found| found.hits > 0)
            .map(|found| found.heading.id)
            .collect();
        let script = MARK_HITS_JS
            .replace("WORDS", &serde_json::to_string(&words).unwrap_or_default())
            .replace("IDS", &serde_json::to_string(&ids).unwrap_or_default());
        spawn(async move {
            let mut eval = document::eval(&script);
            let count = eval.recv::<usize>().await.unwrap_or(0);
            // A later search has its own count.
            if *query.peek() == typed {
                hits.set(count);
                current.set(0);
            }
        });
    });
    // Steps to the mark after or before the one shown, round the ends.
    let mut step = move |forward: bool| {
        let count = *hits.peek();
        if count == 0 {
            return;
        }
        let at = *current.peek();
        let next = if forward {
            (at + 1) % count
        } else {
            (at + count - 1) % count
        };
        current.set(next);
        document::eval(&SHOW_HIT_JS.replace("INDEX", &next.to_string()));
    };
    let total = *hits.read();
    let found_text = if !searching {
        String::new()
    } else if total == 0 {
        tr!("No matches").to_string()
    } else {
        // i18n: which match of the guide's search is shown: {current} of {total}.
        tr!("{current} of {total}", current = *current.read() + 1, total)
    };
    rsx! {
        div { class: "guide-head",
            h2 { {tr!("Using MAGPIEdx")} }
            div { class: "guide-search", role: "search",
                input {
                    class: "guide-search-box",
                    r#type: "search",
                    placeholder: tr!("Search the guide"),
                    "aria-label": tr!("Search the guide"),
                    title: crate::shortcuts::keys_in_text(tr!("Every word must be in a section for it to be found. Enter goes to the next match, Shift+Enter to the one before, Escape clears the search.")),
                    // The box keeps what is typed, as Settings' search does.
                    oninput: move |event| query.set(event.value()),
                    onkeydown: move |event| {
                        match event.key() {
                            Key::Enter => {
                                event.prevent_default();
                                step(!event.modifiers().shift());
                            }
                            // Escape clears a search first, then closes.
                            Key::Escape if !query.read().is_empty() => {
                                query.set(String::new());
                                document::eval(
                                    "const box = document.querySelector('.guide-search-box'); if (box) { box.value = ''; }",
                                );
                            }
                            Key::Escape => return,
                            _ => {}
                        }
                        // Typing here isn't a shortcut.
                        event.stop_propagation();
                    },
                }
                if searching {
                    span { class: "guide-found muted", "aria-live": "polite", "{found_text}" }
                    button {
                        class: "icon-button",
                        r#type: "button",
                        title: crate::shortcuts::keys_in_text(tr!("The match before (Shift+Enter)")),
                        "aria-label": tr!("Previous match"),
                        disabled: total == 0,
                        onclick: move |_| step(false),
                        "↑"
                    }
                    button {
                        class: "icon-button",
                        r#type: "button",
                        title: tr!("The next match (Enter)"),
                        "aria-label": tr!("Next match"),
                        disabled: total == 0,
                        onclick: move |_| step(true),
                        "↓"
                    }
                }
            }
            button { class: "primary", onclick: move |_| dialog.set(None), {trc!("verb", "Close")} }
        }
        div { class: "guide-body",
            nav { class: "guide-contents", "aria-label": tr!("Contents"),
                if searching && shown.is_empty() {
                    p { class: "guide-none muted", {tr!("No section has every word searched.")} }
                }
                for found in shown.into_iter() {
                    {
                        let heading = found.heading.clone();
                        let id = heading.id.clone();
                        rsx! {
                            button {
                                key: "{heading.id}",
                                class: if heading.level == 2 { "guide-part" } else { "guide-section" },
                                onclick: move |_| go_to(&id),
                                "{heading.text}"
                                if found.hits > 0 {
                                    span { class: "guide-hits", title: tr!("Matches in this section"), "{found.hits}" }
                                }
                            }
                        }
                    }
                }
            }
            // Its links within it scroll here (GO_TO_LINK).
            article {
                class: "guide-text",
                dangerous_inner_html: "{html}",
            }
        }
    }
}

/// A link within the guide's click: scroll to the heading its href names,
/// and stop the click there, since the app's own click listener (Dioxus's,
/// at its root) would otherwise open the link in the browser.
const GO_TO_LINK: &str = "event.preventDefault(); event.stopPropagation(); var heading = document.getElementById(decodeURIComponent(this.getAttribute('href').slice(1))); if (heading) { heading.scrollIntoView({block: 'start'}); } return false;";

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn each_platform_reads_its_own_passages_and_keys() {
        let text = "Save (Ctrl+S).<!--mac--> On a Mac, the menus are in the menu bar.<!--/mac--><!--not-mac--> The menus are in the window.<!--/not-mac--> End.";
        assert_eq!(
            guide_for_platform(text, true),
            "Save (⌘S). On a Mac, the menus are in the menu bar. End."
        );
        assert_eq!(
            guide_for_platform(text, false),
            "Save (Ctrl+S). The menus are in the window. End."
        );
        for mac in [true, false] {
            let guide = guide_for_platform(GUIDE, mac);
            assert!(!guide.contains("<!--mac") && !guide.contains("<!--/mac"));
            assert!(!guide.contains("not-mac-->"));
            assert_eq!(
                render_guide(&guide).headings.len(),
                render_guide(GUIDE).headings.len()
            );
        }
        let mac = guide_for_platform(GUIDE, true);
        assert!(
            !mac.contains("Ctrl+"),
            "a key the Mac guide still writes as Ctrl+"
        );
        assert!(mac.contains("File ▸ New game…") && !mac.contains("MAGPIEdx ▸ New game…"));
    }

    #[test]
    fn a_search_finds_the_sections_holding_every_word() {
        let guide = render_guide(GUIDE);
        // Every heading shows with nothing searched.
        assert_eq!(
            search_headings(&guide.headings, &[]).len(),
            guide.headings.len()
        );
        let found = search_headings(&guide.headings, &search_words("Ctrl+X exchange"));
        let sections: Vec<&str> = found
            .iter()
            .filter(|found| found.hits > 0)
            .map(|found| found.heading.text.as_str())
            .collect();
        assert!(sections.contains(&"Annotating a game"), "{sections:?}");
        // Its part shows above it, with no count of its own.
        assert!(found
            .iter()
            .any(|found| found.heading.text == "Journeys" && found.hits == 0));
        assert!(search_headings(&guide.headings, &search_words("zzyzx")).is_empty());
    }

    #[test]
    fn hits_count_as_the_page_marks_them() {
        let words = search_words("Rack ra");
        assert_eq!(hit_count("the rack, a rack, rat", &words), 3);
        assert_eq!(hit_count("nothing", &words), 0);
    }

    #[test]
    fn every_link_in_the_guide_goes_to_one_of_its_headings() {
        let ids: Vec<String> = render_guide(GUIDE)
            .headings
            .iter()
            .map(|heading| heading.id.clone())
            .collect();
        assert!(ids.contains(&"guide-simulation-sim".to_string()));
        for (language, markdown) in std::iter::once((Language::English, GUIDE)).chain(GUIDES) {
            let guide = render_guide(markdown);
            assert!(guide.headings.len() > 10);
            let mut rest = guide.html.as_str();
            let mut links = 0;
            while let Some(start) = rest.find("href=\"#") {
                rest = &rest[start + 7..];
                let end = rest.find('"').unwrap();
                // A heading with accents is linked to as the HTML writes
                // it, percent-encoded (GO_TO_LINK decodes it).
                let target = percent_decoded(&rest[..end]);
                assert!(
                    guide.html.contains(&format!("id=\"{target}\"")),
                    "{}: no heading for the link to #{target}",
                    language.code()
                );
                links += 1;
            }
            assert!(links > 0);
        }
    }

    fn percent_decoded(text: &str) -> String {
        let bytes = text.as_bytes();
        let mut out = Vec::new();
        let mut at = 0;
        while at < bytes.len() {
            if bytes[at] == b'%' && at + 2 < bytes.len() {
                out.push(u8::from_str_radix(&text[at + 1..at + 3], 16).unwrap());
                at += 3;
            } else {
                out.push(bytes[at]);
                at += 1;
            }
        }
        String::from_utf8(out).unwrap()
    }

    /// Each language's guide has the English's parts and sections, in
    /// its order, and the Mac's passages and keys.
    #[test]
    fn every_language_has_the_guide_as_the_english_has_it() {
        let levels = |markdown: &str| -> Vec<u8> {
            render_guide(markdown)
                .headings
                .iter()
                .map(|heading| heading.level)
                .collect()
        };
        let marks = |markdown: &str| {
            [
                "<!--mac-->",
                "<!--/mac-->",
                "<!--not-mac-->",
                "<!--/not-mac-->",
            ]
            .map(|mark| markdown.matches(mark).count())
        };
        for (language, markdown) in GUIDES {
            assert_eq!(levels(markdown), levels(GUIDE), "{}", language.code());
            assert_eq!(marks(markdown), marks(GUIDE), "{}", language.code());
        }
    }

    /// The notes to the guide's editors stay out of the app, in every
    /// language and on every system.
    #[test]
    fn no_guide_shows_its_comments() {
        let text = "Before.\n\n<!--\nA note\non two lines.\n-->\n\nAfter<!-- another -->.";
        assert_eq!(guide_for_platform(text, false), "Before.\n\n\n\nAfter.");
        for language in Language::ALL {
            for mac in [true, false] {
                let guide = guide_for_platform_in(language, guide_in(language), mac);
                let html = render_guide(&guide).html;
                assert!(
                    !html.contains("&lt;!--") && !html.contains("--&gt;"),
                    "{language:?}: the guide shows a comment"
                );
            }
        }
    }

    /// The Mac's rewrite of menu paths is by exact text: each path a guide
    /// names must be worded and spaced as its catalog has it, or a Mac
    /// would show the window menu's.
    #[test]
    fn every_guide_names_the_menu_items_a_mac_rewrites() {
        // As the window's menus have them on a path, after any space.
        let collapsed = |text: &str| text.split_whitespace().collect::<Vec<_>>().join(" ");
        let english = collapsed(GUIDE);
        let guides = std::iter::once((Language::English, GUIDE)).chain(GUIDES);
        for (language, markdown) in guides {
            let code = language.code();
            let mac = guide_for_platform_in(language, markdown, true);
            let mac = collapsed(&mac);
            // The paths left for the rewrite to find: no other platform's.
            let raw = collapsed(markdown);
            let mut known = std::collections::HashMap::<&str, Vec<&str>>::new();
            for (window_menu, item, menu) in MAC_MENUS {
                let english_path = format!("{window_menu} ▸ {item}");
                let window_menu = match window_menu {
                    "MAGPIEdx" => window_menu,
                    other => translate_in(language, Some("menu"), other),
                };
                let written = translate_in(language, None, item);
                known.entry(window_menu).or_default().push(written);
                if !english.contains(&english_path) {
                    continue;
                }
                let path = format!("{window_menu} ▸ {written}");
                assert!(raw.contains(&path), "{code}: the guide never says {path:?}");
                let menu = translate_in(language, Some(MAC_MENU_BAR), menu);
                let mac_item = match translate_in(language, Some(MAC_MENU_BAR), item) {
                    same if same == item => written,
                    own => own,
                };
                let mac_path = format!("{menu} ▸ {mac_item}");
                assert!(mac.contains(&mac_path), "{code}: no {mac_path:?} on a Mac");
                assert!(
                    path == mac_path || !mac.contains(&path),
                    "{code}: {path:?} is left on a Mac"
                );
            }
            // Every path from a window menu names an item of the table, so
            // none is worded or spaced in a way the rewrite misses. A Mac's
            // own passages, which name the menu itself, are left out.
            let window = guide_for_platform_in(language, markdown, false);
            for (window_menu, items) in known {
                for (at, _) in window.match_indices(&format!("{window_menu} ▸")) {
                    let rest = &window[at + window_menu.len() + " ▸".len()..];
                    assert!(
                        items.iter().any(|item| {
                            [" ", "\n"].iter().any(|gap| {
                                rest.strip_prefix(gap)
                                    .is_some_and(|after| after.starts_with(item))
                            })
                        }),
                        "{code}: unknown path {window_menu} ▸{:?}",
                        rest.chars().take(40).collect::<String>()
                    );
                }
            }
        }
    }

    #[test]
    fn headings_are_numbered_when_repeated_and_lose_their_punctuation() {
        let guide = render_guide(
            "## Playing against MAGPIE\n\n### Playing against MAGPIE\n\n### Pre-endgame (PEG)\n",
        );
        let ids: Vec<&str> = guide
            .headings
            .iter()
            .map(|heading| heading.id.as_str())
            .collect();
        assert_eq!(
            ids,
            [
                "guide-playing-against-magpie",
                "guide-playing-against-magpie-1",
                "guide-pre-endgame-peg"
            ]
        );
        assert!(guide
            .html
            .contains("<h2 id=\"guide-playing-against-magpie\">"));
    }
}
