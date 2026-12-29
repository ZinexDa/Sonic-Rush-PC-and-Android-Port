fn main() {
    // Track new files as well as edits when the menu is exported after a clean build.
    println!("cargo:rerun-if-changed=../web/launcher");
    // Source builds have a generic icon until the optional local icon export.
    println!("cargo:rerun-if-changed=icons/launcher.ico");
    if !std::path::Path::new("icons/launcher.ico").exists() {
        std::fs::copy("icons/icon.ico", "icons/launcher.ico").expect("launcher icon");
    }
    tauri_build::build()
}
