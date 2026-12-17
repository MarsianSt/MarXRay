fn main() {
    let source = std::path::Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("zstd")
        .join("zstd.c");
    cc::Build::new()
        .file(&source)
        .warnings(false)
        .compile("xr_zstd");
    println!("cargo:rerun-if-changed={}", source.display());
}
