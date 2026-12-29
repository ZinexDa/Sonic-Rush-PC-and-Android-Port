fn main() {
    // Source builds have a generic icon until the optional local icon export.
    println!("cargo:rerun-if-changed=icons/launcher.ico");
    if !std::path::Path::new("icons/launcher.ico").exists() {
        std::fs::copy("icons/icon.ico", "icons/launcher.ico").expect("launcher icon");
    }
    tauri_build::build()
}
