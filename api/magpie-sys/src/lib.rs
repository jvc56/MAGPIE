//! Raw bindings to the C engine's public API. `magpie-client` wraps them;
//! nothing else uses this crate (§2, rule 1).
#![allow(non_camel_case_types, non_upper_case_globals, non_snake_case)]

include!(concat!(env!("OUT_DIR"), "/bindings.rs"));

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::{CStr, CString};

    #[test]
    fn the_dispatcher_answers_hello() {
        let paths = CString::new("../../data").unwrap();
        let request = CString::new(r#"{"id":1,"type":"hello"}"#).unwrap();
        unsafe {
            let engine = magpie_engine_create(paths.as_ptr());
            let reply = magpie_engine_request(engine, request.as_ptr());
            let text = CStr::from_ptr(reply).to_str().unwrap().to_owned();
            magpie_free_string(reply);
            magpie_engine_destroy(engine);
            assert!(text.contains("\"protocol\":1"), "{text}");
        }
    }
}
