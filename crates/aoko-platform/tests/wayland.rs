//! Opt-in integration gate for runtime `ptrace` + `dlopen` injection into a
//! plain JVM running a native Wayland LWJGL 3 OpenGL window (no `-javaagent`).
#![cfg(target_os = "linux")]

use aoko_platform::{LinuxBridgeInjector, NativeBridgeInjector};
use aoko_protocol::codec::{Decoder, Inbound};
use std::io::{BufRead, BufReader, Write};
use std::net::TcpStream;
use std::path::Path;
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

#[test]
#[ignore = "requires Wayland, a free bridge port, GLFW 3.4, LWJGL 3 and bridge_261.so (docs/linux.md)"]
fn runtime_injection_reports_window_and_cursor_mode_without_javaagent() {
    let bridge = std::env::var("AOKO_TEST_BRIDGE").expect("absolute path to bridge_261.so");
    let glfw = std::env::var("AOKO_TEST_GLFW").expect("absolute path to Wayland libglfw.so.3");
    let mut game = Command::new("java")
        .env_remove("DISPLAY")
        .arg(format!("-Dorg.lwjgl.glfw.libname={glfw}"))
        .arg("../../McInjector/tests/WaylandInjectSmoke.java")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .expect("launch plain LWJGL JVM");

    let mut stdout = BufReader::new(game.stdout.take().expect("stdout pipe"));
    let mut ready = String::new();
    stdout.read_line(&mut ready).expect("wait for READY");
    assert_eq!(ready.trim(), "READY", "unexpected JVM output: {ready:?}");

    let report = LinuxBridgeInjector::new()
        .inject(game.id(), Path::new(&bridge))
        .expect("runtime ptrace + dlopen injection failed");
    assert_eq!(report.pid, game.id());
    assert!(report.remote_base.is_some());
    assert!(
        LinuxBridgeInjector::owns_listener(game.id(), aoko_protocol::BRIDGE_PORT),
        "bridge did not bind loopback port after injection"
    );

    let stream = TcpStream::connect(("127.0.0.1", aoko_protocol::BRIDGE_PORT)).expect("connect");
    stream
        .set_read_timeout(Some(Duration::from_secs(5)))
        .expect("timeout");
    let mut lines = BufReader::new(stream).lines();
    let mut decoder = Decoder::new();
    let first = lines.next().expect("handshake").expect("read handshake");
    let Inbound::Capabilities(caps) = decoder.ingest(&first) else {
        panic!("expected capabilities handshake, got: {first}");
    };
    assert!(caps.supports_state_field("windowFocused"));
    assert!(caps.supports_module("cheststealer"));
    assert!(caps.supports_module("refill"));

    let deadline = Instant::now() + Duration::from_secs(20);
    let mut input = game.stdin.take().expect("control pipe");
    for captured in [false, true] {
        loop {
            assert!(
                Instant::now() < deadline,
                "focus or capture={captured} never arrived"
            );
            let line = lines.next().expect("state").expect("read state");
            let Inbound::State { state, .. } = decoder.ingest(&line) else {
                continue;
            };
            assert_eq!(state.window_pid, game.id());
            if state.window_focused && state.cursor_captured == captured {
                assert!(state.viewport_width > 0 && state.viewport_height > 0);
                break;
            }
        }
        input
            .write_all(if captured { b"q" } else { b"c" })
            .expect("control JVM");
    }
    drop(lines);
    assert!(game.wait().expect("wait for JVM exit").success());
}

#[test]
#[ignore = "requires Xvfb, a free bridge port, LWJGL 2 and bridge.so"]
fn legacy_runtime_injection_reports_viewport_without_javaagent() {
    let bridge = std::env::var("AOKO_TEST_LEGACY_BRIDGE").expect("absolute path to bridge.so");
    let cp = std::env::var("AOKO_TEST_LEGACY_CP").expect("LWJGL 2 classpath");
    let dir = std::env::var("AOKO_TEST_LEGACY_DIR").expect("LWJGL 2 native dir");
    let mut game = Command::new("java")
        .current_dir(&dir)
        .arg("-Djava.library.path=.")
        .arg("-cp")
        .arg(&cp)
        .arg("Legacy")
        .arg("--version")
        .arg("1.8.9")
        .spawn()
        .expect("launch plain LWJGL 2 JVM");

    std::thread::sleep(Duration::from_secs(2));
    let report = LinuxBridgeInjector::new()
        .inject(game.id(), Path::new(&bridge))
        .expect("legacy ptrace + dlopen injection failed");
    assert_eq!(report.pid, game.id());
    assert!(report.remote_base.is_some());
    assert!(
        LinuxBridgeInjector::owns_listener(game.id(), aoko_protocol::BRIDGE_PORT),
        "legacy bridge did not bind loopback port after injection"
    );

    let stream = TcpStream::connect(("127.0.0.1", aoko_protocol::BRIDGE_PORT)).expect("connect");
    stream
        .set_read_timeout(Some(Duration::from_secs(5)))
        .expect("timeout");
    let mut lines = BufReader::new(stream).lines();
    let mut decoder = Decoder::new();
    let first = lines.next().expect("handshake").expect("read handshake");
    let Inbound::Capabilities(caps) = decoder.ingest(&first) else {
        panic!("expected capabilities handshake, got: {first}");
    };
    assert!(caps.supports_module("cheststealer"));
    assert!(caps.supports_module("refill"));

    let deadline = Instant::now() + Duration::from_secs(10);
    loop {
        assert!(Instant::now() < deadline, "legacy viewport never arrived");
        let line = lines.next().expect("state").expect("read state");
        let Inbound::State { state, .. } = decoder.ingest(&line) else {
            continue;
        };
        if state.window_pid == game.id()
            && state.viewport_width == 800
            && state.viewport_height == 600
        {
            break;
        }
    }
    drop(lines);
    let _ = game.kill();
    let _ = game.wait();
}
