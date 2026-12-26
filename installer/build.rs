//! Gives the programs their icon and the name Windows shows for them.
fn main() {
    println!("cargo:rerun-if-changed=brand/restrike.ico");
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") {
        let mut r = winresource::WindowsResource::new();
        r.set_icon("brand/restrike.ico");
        r.set("ProductName", "Restrike");
        r.set("FileDescription", "Restrike");
        r.set(
            "LegalCopyright",
            "Unofficial. Built on inFAMOUSreborn Tuned by dombom645 and inFAMOUSreborn by whompay.",
        );
        if let Err(e) = r.compile() {
            // Only cosmetic: build without the icon rather than not at all.
            println!("cargo:warning=no program icon: {e}");
        }
    }
}
