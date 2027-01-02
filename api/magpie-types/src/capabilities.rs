use serde::{Deserialize, Serialize};

/// What an engine says of itself when it is greeted, for the app to choose
/// one for a game. Every field is empty from an engine that doesn't say, as
/// those before these fields don't.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase", default)]
pub struct EngineCapabilities {
    /// The rows of the boards it plays on.
    pub board_dim: Option<usize>,
    /// The tiles of a full rack.
    pub rack_size: Option<usize>,
    /// The variants it plays.
    pub variants: Vec<VariantCapabilities>,
}

/// A variant an engine plays.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct VariantCapabilities {
    /// As a GCG's header has it ([`crate::GcgHeader::variant`]).
    pub name: String,
    /// What a lexicon needs besides its words, such as "alphagrams"; `None`
    /// when any will do. A variant with a need the app doesn't know can't be
    /// offered.
    #[serde(default)]
    pub needs: Option<String>,
    /// The analyses that run on its games: an analysis request's kinds, and
    /// "threats".
    pub analyses: Vec<String>,
}

impl EngineCapabilities {
    /// The variant of that name, when the engine plays it.
    pub fn variant(&self, name: &str) -> Option<&VariantCapabilities> {
        self.variants.iter().find(|variant| variant.name == name)
    }
}

impl VariantCapabilities {
    pub fn runs(&self, analysis: &str) -> bool {
        self.analyses.iter().any(|known| known == analysis)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{GcgHeader, HeaderBoard};

    #[test]
    fn reads_what_an_engine_plays() {
        let engine: EngineCapabilities = serde_json::from_str(
            r#"{"id":1,"protocol":1,"version":"v1","boardDim":21,"rackSize":7,"variants":[
                {"name":"classic","analyses":["sim","threats"]},
                {"name":"wordsmog","needs":"alphagrams","analyses":["sim"]}]}"#,
        )
        .unwrap();
        assert_eq!((engine.board_dim, engine.rack_size), (Some(21), Some(7)));
        assert!(engine.variant("classic").unwrap().runs("threats"));
        let wordsmog = engine.variant("wordsmog").unwrap();
        assert_eq!(wordsmog.needs.as_deref(), Some("alphagrams"));
        assert!(wordsmog.runs("sim") && !wordsmog.runs("threats"));
        assert_eq!(engine.variant("lonify"), None);
    }

    #[test]
    fn reads_an_older_engine() {
        let engine: EngineCapabilities =
            serde_json::from_str(r#"{"id":1,"protocol":1,"version":"v1"}"#).unwrap();
        assert_eq!(engine, EngineCapabilities::default());
        let header = r#"{"id":1,"lexicon":"CSW24","lexiconFromHeader":true,"players":[
            {"nickname":"a","name":"A"},{"nickname":"b","name":"B"}]"#;
        let older: GcgHeader = serde_json::from_str(&format!("{header}}}")).unwrap();
        assert_eq!((older.variant, older.board), (None, None));
        let newer: GcgHeader = serde_json::from_str(&format!(
            r#"{header},"variant":"classic","board":{{"name":"mine"}}}}"#
        ))
        .unwrap();
        assert_eq!(newer.variant.as_deref(), Some("classic"));
        let board = HeaderBoard {
            name: "mine".into(),
            dim: None,
        };
        assert_eq!(newer.board, Some(board));
    }
}
