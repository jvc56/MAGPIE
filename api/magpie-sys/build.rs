//! Builds the engine with the Makefile's portable, non-LTO `gui_core` flavor
//! (§7.1, D23) and generates bindings to its public headers.

use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;

fn make(repo: &Path, target: &str, extra: &[String]) -> Command {
    let mut command = Command::new(env::var("MAKE").unwrap_or_else(|_| "make".into()));
    command
        .current_dir(repo)
        .arg(target)
        .arg("BUILD=gui_core")
        .args(extra);
    command
}

/// Where `target`'s C compiler has its library `name`: a full path, or
/// `name` alone when it has none. The compiler's variable may hold
/// arguments too ("xcrun clang -arch x86_64").
fn compiler_file(target: &str, name: &str) -> PathBuf {
    let compiler = env::var(format!("CC_{}", target.replace('-', "_")))
        .or_else(|_| env::var(format!("CC_{target}")))
        .unwrap_or_else(|_| "cc".into());
    let mut words = compiler.split_whitespace();
    let output = Command::new(words.next().unwrap_or("cc"))
        .args(words)
        .arg(format!("-print-file-name={name}"))
        .output()
        .expect("the C compiler runs");
    PathBuf::from(String::from_utf8(output.stdout).unwrap().trim())
}

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo = manifest.join("../..").canonicalize().unwrap();
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap();
    // The released command line's instruction-set level.
    let march = env::var("MAGPIE_PORTABLE_MARCH").unwrap_or_else(|_| {
        match arch.as_str() {
            "aarch64" => "armv8-a",
            _ => "nehalem",
        }
        .into()
    });
    let mut extra = vec![format!("PORTABLE_MARCH={march}")];
    // A cross build names its C compiler and archiver (llvm-mingw for
    // Windows), as cc-rs does.
    let target = env::var("TARGET").unwrap();
    let target_underscored = target.replace('-', "_");
    for (variable, make_variable) in [("CC", "CC"), ("AR", "AR")] {
        if let Ok(value) = env::var(format!("{variable}_{target_underscored}"))
            .or_else(|_| env::var(format!("{variable}_{target}")))
        {
            extra.push(format!("{make_variable}={value}"));
        }
    }
    let status = make(&repo, "core_lib", &extra).status().expect("make runs");
    assert!(status.success(), "make core_lib BUILD=gui_core failed");
    let output = make(&repo, "core_lib_path", &extra)
        .arg("-s")
        .output()
        .expect("make runs");
    let library = repo.join(String::from_utf8(output.stdout).unwrap().trim());
    println!(
        "cargo:rustc-link-search=native={}",
        library.parent().unwrap().display()
    );
    println!("cargo:rustc-link-lib=static=magpie_core");
    println!("cargo:rustc-link-lib=m");
    match os.as_str() {
        "windows" => {
            println!("cargo:rustc-link-lib=winhttp");
            // The engine's threads are MinGW's winpthreads, which Rust's own
            // std doesn't use; linked in, so no libwinpthread-1.dll ships.
            // rustc finds static libraries itself, in the compiler's folder.
            let winpthread = compiler_file(&target, "libwinpthread.a");
            if let Some(folder) = winpthread.parent().filter(|_| winpthread.is_absolute()) {
                println!("cargo:rustc-link-search=native={}", folder.display());
            }
            println!("cargo:rustc-link-lib=static=winpthread");
        }
        "linux" => {
            println!("cargo:rustc-link-lib=dl");
            println!("cargo:rustc-link-lib=pthread");
        }
        // The belief networks use Accelerate there (the Makefile defines
        // BELIEF_USE_BLAS on macOS).
        "macos" => {
            println!("cargo:rustc-link-lib=framework=Accelerate");
            // The engine asks an Intel processor whether it has AVX2
            // (nn_kernels.c), which clang answers from its own run-time
            // library. clang links that by itself, but not for rustc, which
            // links with -nodefaultlibs.
            if arch == "x86_64" {
                let library = compiler_file(&target, "libclang_rt.osx.a");
                let folder = library
                    .parent()
                    .filter(|_| library.is_absolute())
                    .expect("clang has its run-time library, libclang_rt.osx.a");
                println!("cargo:rustc-link-search=native={}", folder.display());
                println!("cargo:rustc-link-lib=clang_rt.osx");
            }
        }
        _ => {}
    }
    for watched in ["src", "Makefile"] {
        println!("cargo:rerun-if-changed={}", repo.join(watched).display());
    }
    println!("cargo:rerun-if-changed=wrapper.h");
    println!("cargo:rerun-if-env-changed=MAGPIE_PORTABLE_MARCH");

    let bindings = bindgen::Builder::default()
        .header(manifest.join("wrapper.h").to_string_lossy())
        .allowlist_function("magpie_.*")
        .allowlist_type("cmd_exit_code|magpie_thread_status")
        .default_enum_style(bindgen::EnumVariation::Rust {
            non_exhaustive: false,
        })
        .generate()
        .expect("bindgen generates the bindings");
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    bindings
        .write_to_file(out.join("bindings.rs"))
        .expect("the bindings are written");
}
