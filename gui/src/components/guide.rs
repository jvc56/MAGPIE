//! Help ▸ Using MAGPIEdx: the user guide, USING_MAGPIEDX.md, rendered in
//! the app, with its sections listed beside it to go to.

use crate::state::AppState;
use dioxus::prelude::*;
use pulldown_cmark::{html, CowStr, Event, HeadingLevel, Options, Parser, Tag, TagEnd};

/// The guide, built into the app.
const GUIDE: &str = include_str!("../../USING_MAGPIEDX.md");

/// What the guide's headings' ids start with, so none is an id the app
/// has elsewhere.
const ID_PREFIX: &str = "guide-";

/// A heading in the contents list: its level (2 for a part, 3 for a
/// section), its text and its id.
#[derive(Clone, Debug, PartialEq)]
pub struct GuideHeading {
    pub level: u8,
    pub text: String,
    pub id: String,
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
    let guide = use_hook(|| render_guide(GUIDE));
    let html = guide.html.clone();
    rsx! {
        div { class: "guide-head",
            h2 { "Using MAGPIEdx" }
            button { class: "primary", onclick: move |_| dialog.set(None), "Close" }
        }
        div { class: "guide-body",
            nav { class: "guide-contents", "aria-label": "Contents",
                for heading in guide.headings.iter().cloned() {
                    button {
                        key: "{heading.id}",
                        class: if heading.level == 2 { "guide-part" } else { "guide-section" },
                        onclick: move |_| go_to(&heading.id),
                        "{heading.text}"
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
const GO_TO_LINK: &str = "event.preventDefault(); event.stopPropagation(); var heading = document.getElementById(this.getAttribute('href').slice(1)); if (heading) { heading.scrollIntoView({block: 'start'}); } return false;";

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_link_in_the_guide_goes_to_one_of_its_headings() {
        let guide = render_guide(GUIDE);
        assert!(guide.headings.len() > 10);
        let ids: Vec<&str> = guide
            .headings
            .iter()
            .map(|heading| heading.id.as_str())
            .collect();
        let mut rest = guide.html.as_str();
        let mut links = 0;
        while let Some(start) = rest.find("href=\"#") {
            rest = &rest[start + 7..];
            let end = rest.find('"').unwrap();
            let target = &rest[..end];
            assert!(
                guide.html.contains(&format!("id=\"{target}\"")),
                "no heading for the link to #{target}"
            );
            links += 1;
        }
        assert!(links > 0);
        assert!(ids.contains(&"guide-simulation-sim"));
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
