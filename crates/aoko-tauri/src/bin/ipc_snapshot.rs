//! Prints the IPC contract snapshot.
//!
//! `npm --prefix ui run contract:snapshot` runs this and writes
//! `ui/src/ipc/contract.snapshot.json`, and `cargo test -p aoko-tauri --test ipc_contract`
//! fails when the committed file and this output disagree. The generator lives in the library
//! (`aoko_tauri::ipc::contract::snapshot`) so the test and the binary can never disagree about
//! what the contract is.

fn main() {
    let document = aoko_tauri::ipc::contract::snapshot();
    match serde_json::to_string_pretty(&document) {
        Ok(text) => println!("{text}"),
        Err(error) => {
            eprintln!("the contract snapshot could not be serialized: {error}");
            std::process::exit(1);
        }
    }
}
