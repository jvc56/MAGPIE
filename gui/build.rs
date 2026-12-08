//! The release link on Linux runs gcc's link-time optimization over the
//! engine (D23): magpie-sys builds it with gcc as fat LTO objects (the
//! Makefile's gui_core flavor), and optimized across its files in the app's
//! own link it runs as fast as the released command line, which is linked
//! the same way; its plain machine code is a few percent slower. Rust links
//! with its bundled lld by default, which can't read gcc's bytecode, so this
//! link uses the system's GNU ld. Other targets, debug builds, and a C
//! compiler other than gcc link the objects' machine code as it is.

use std::process::Command;

/// LTO's parallel jobs: about a minute of work, in bounded memory.
const LTO_JOBS: u32 = 4;

fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=CC");
    let linux_gnu = std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("linux")
        && std::env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("gnu");
    let release = std::env::var("PROFILE").as_deref() == Ok("release");
    if linux_gnu && release && compiler_is_gcc() {
        println!("cargo:rustc-link-arg-bins=-fuse-ld=bfd");
        println!("cargo:rustc-link-arg-bins=-flto={LTO_JOBS}");
    }
}

/// Whether `$CC` (or `cc`), which builds the engine and drives the link, is
/// gcc, told as the Makefile tells it: Ubuntu's names itself only in its
/// copyright line.
fn compiler_is_gcc() -> bool {
    let compiler = std::env::var("CC").unwrap_or_else(|_| "cc".into());
    Command::new(compiler)
        .arg("--version")
        .output()
        .map(|output| {
            let text = String::from_utf8_lossy(&output.stdout);
            text.contains("Free Software Foundation") || text.contains("GCC")
        })
        .unwrap_or(false)
}
