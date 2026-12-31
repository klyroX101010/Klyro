fn main() {
    // rook-render pulls in a C++ archive through rook-content (intel_tex_2's
    // ISPC kernels); Rust's test and tool links need the C++ runtime for it.
    if std::env::var("CARGO_CFG_TARGET_OS").is_ok_and(|os| os == "linux") {
        println!("cargo:rustc-link-lib=dylib=stdc++");
    }
    println!("cargo:rerun-if-changed=build.rs");
}
