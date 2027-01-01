//! Linux x86_64 `ptrace` + remote `dlopen` shared-library injector.
//!
//! Resolves `mmap`, `munmap`, `dlopen` and `dlerror` directly from the target
//! process's mapped `libc` / `libdl` ELF symbol tables, allocates a temporary
//! page in the target for the absolute library path, invokes `dlopen` with
//! `RTLD_NOW | RTLD_LOCAL`, unmaps the temporary buffer, restores the exact
//! original register state, and detaches.

#![cfg(target_arch = "x86_64")]

use std::ffi::CString;
use std::fs;
use std::os::unix::ffi::OsStrExt;
use std::path::Path;
use std::time::{Duration, Instant};

use crate::PlatformError;

const PTRACE_PEEKDATA: libc::c_uint = 2;
const PTRACE_POKEDATA: libc::c_uint = 5;
const PTRACE_CONT: libc::c_uint = 7;
const PTRACE_GETREGS: libc::c_uint = 12;
const PTRACE_SETREGS: libc::c_uint = 13;
const PTRACE_ATTACH: libc::c_uint = 16;
const PTRACE_DETACH: libc::c_uint = 17;

const ELF_MAGIC: &[u8; 4] = b"\x7fELF";
const ELFCLASS64: u8 = 2;
const SHT_DYNSYM: u32 = 11;
const PT_LOAD: u32 = 1;
const STT_GNU_IFUNC: u8 = 10;
const RTLD_DLOPEN_FLAG: u64 = 0x8000_0000;
const ATTACH_TIMEOUT: Duration = Duration::from_secs(5);
const REMOTE_CALL_TIMEOUT: Duration = Duration::from_secs(15);

#[derive(Debug, Clone)]
struct MappedRegion {
    start: u64,
    offset: u64,
    path: String,
}

#[derive(Debug, Clone, Copy)]
struct RemoteSymbols {
    mmap: u64,
    munmap: u64,
    dlopen: u64,
    dlopen_flags: u64,
    dlerror: Option<u64>,
}

struct PtraceGuard {
    pid: libc::pid_t,
    orig_regs: Option<libc::user_regs_struct>,
    skip_restore: bool,
    attached: bool,
}

impl Drop for PtraceGuard {
    fn drop(&mut self) {
        if !self.attached {
            return;
        }
        if !self.skip_restore {
            if let Some(regs) = self.orig_regs.as_ref() {
                // SAFETY: `pid` is stopped under our ptrace attach and `regs` is a valid snapshot.
                unsafe {
                    let _ = libc::ptrace(
                        PTRACE_SETREGS,
                        self.pid,
                        std::ptr::null_mut::<libc::c_void>(),
                        regs as *const libc::user_regs_struct as *mut libc::c_void,
                    );
                }
            }
        }
        // SAFETY: detaching a stopped tracee resumes it cleanly.
        unsafe {
            let _ = libc::ptrace(
                PTRACE_DETACH,
                self.pid,
                std::ptr::null_mut::<libc::c_void>(),
                std::ptr::null_mut::<libc::c_void>(),
            );
        }
        self.attached = false;
    }
}

/// Injects `library` (must be an existing file) into running process `pid`.
pub(super) fn inject_shared_library(pid: u32, library: &Path) -> Result<u64, PlatformError> {
    let abs = fs::canonicalize(library).map_err(|err| {
        PlatformError::os(
            "resolve bridge library path",
            format!("{}: {err}", library.display()),
        )
    })?;
    let c_path = CString::new(abs.as_os_str().as_bytes())
        .map_err(|_| PlatformError::os("encode bridge path", "library path contains NUL byte"))?;
    let path_bytes = c_path.as_bytes_with_nul();

    let page_size = unsafe { libc::sysconf(libc::_SC_PAGESIZE) } as usize;
    let map_len = if page_size >= 4096 { page_size } else { 4096 };
    if path_bytes.len() > map_len {
        return Err(PlatformError::os(
            "validate bridge path",
            "library path exceeds one memory page",
        ));
    }

    let symbols = resolve_remote_symbols(pid)?;
    let tracee = pid as libc::pid_t;

    // SAFETY: standard ptrace attach to target PID.
    if unsafe {
        libc::ptrace(
            PTRACE_ATTACH,
            tracee,
            std::ptr::null_mut::<libc::c_void>(),
            std::ptr::null_mut::<libc::c_void>(),
        )
    } == -1
    {
        let err = std::io::Error::last_os_error();
        return Err(format_attach_error(pid, &err));
    }

    let mut guard = PtraceGuard {
        pid: tracee,
        orig_regs: None,
        skip_restore: false,
        attached: true,
    };

    if let Err(err) = wait_for_attach_stop(tracee, ATTACH_TIMEOUT) {
        guard.skip_restore = true;
        return Err(err);
    }
    let orig_regs = get_regs(tracee)?;
    guard.orig_regs = Some(orig_regs);

    let remote_buf = match call_remote(
        tracee,
        &orig_regs,
        symbols.mmap,
        [
            0,
            map_len as u64,
            (libc::PROT_READ | libc::PROT_WRITE) as u64,
            (libc::MAP_PRIVATE | libc::MAP_ANONYMOUS) as u64,
            u64::MAX,
            0,
        ],
    ) {
        Ok(addr) => addr,
        Err(err) => {
            guard.skip_restore = true;
            return Err(err);
        }
    };
    if remote_buf == 0 || remote_buf == u64::MAX || remote_buf >= 0xffff_ffff_ffff_f000 {
        return Err(PlatformError::os(
            "allocate path buffer in target",
            format!("remote mmap returned {remote_buf:#x}"),
        ));
    }

    let mut thread_faulted = false;
    let dlopen_res = (|| -> Result<u64, PlatformError> {
        write_memory(tracee, remote_buf, path_bytes)?;
        let handle = match call_remote(
            tracee,
            &orig_regs,
            symbols.dlopen,
            [remote_buf, symbols.dlopen_flags, 0, 0, 0, 0],
        ) {
            Ok(h) => h,
            Err(err) => {
                thread_faulted = true;
                return Err(err);
            }
        };
        if handle == 0 {
            let reason = match symbols.dlerror {
                Some(dlerror_addr) => match call_remote(tracee, &orig_regs, dlerror_addr, [0; 6]) {
                    Ok(msg_ptr) if msg_ptr != 0 => read_c_string(tracee, msg_ptr, 512)
                        .unwrap_or_else(|_| "dlopen returned NULL".into()),
                    Ok(_) => "dlopen returned NULL".into(),
                    Err(err) => {
                        thread_faulted = true;
                        format!("dlopen returned NULL (dlerror call failed: {err})")
                    }
                },
                None => "dlopen returned NULL".into(),
            };
            return Err(PlatformError::os("load bridge library in target", reason));
        }
        Ok(handle)
    })();

    // Only invoke remote munmap when the tracee thread remained healthy; if dlopen
    // or dlerror faulted or timed out, skip secondary remote calls and detach cleanly.
    if thread_faulted {
        guard.skip_restore = true;
    } else {
        let _ = call_remote(
            tracee,
            &orig_regs,
            symbols.munmap,
            [remote_buf, map_len as u64, 0, 0, 0, 0],
        );
    }

    drop(guard);
    dlopen_res
}

fn shell_quote(arg: &str) -> String {
    if !arg.is_empty()
        && arg
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"/_.-+=:@".contains(&b))
    {
        return arg.to_owned();
    }
    format!("'{}'", arg.replace('\'', "'\\''"))
}

fn format_attach_error(pid: u32, err: &std::io::Error) -> PlatformError {
    if err.raw_os_error() == Some(libc::EPERM) {
        let scope = fs::read_to_string("/proc/sys/kernel/yama/ptrace_scope")
            .ok()
            .map(|s| s.trim().to_owned());
        if matches!(scope.as_deref(), Some("1" | "2" | "3")) {
            let exe = std::env::current_exe()
                .map(|path| shell_quote(&path.to_string_lossy()))
                .unwrap_or_else(|_| "/path/to/Aoko".to_owned());
            return PlatformError::permission_denied(format!(
                "Cannot attach to PID {pid} (yama ptrace_scope={}). Grant CAP_SYS_PTRACE to Aoko \
                 (`sudo setcap cap_sys_ptrace+ep {exe}`) or allow same-user ptrace \
                 (`echo 0 | sudo tee /proc/sys/kernel/yama/ptrace_scope`).",
                scope.unwrap_or_default()
            ));
        }
        return PlatformError::permission_denied(format!(
            "Cannot attach to PID {pid}: {err}. Run Aoko and Minecraft as the same user or grant \
             CAP_SYS_PTRACE."
        ));
    }
    PlatformError::os("ptrace attach", format!("PID {pid}: {err}"))
}

fn wait_for_attach_stop(pid: libc::pid_t, timeout: Duration) -> Result<(), PlatformError> {
    let deadline = Instant::now() + timeout;
    loop {
        let sig = wait_for_stop(pid, deadline)?;
        if sig == libc::SIGSTOP {
            return Ok(());
        }
        // Re-deliver any intervening signal that beat SIGSTOP to the queue so
        // the JVM does not lose it and SIGSTOP is not left pending for call_remote.
        let forward = if sig == libc::SIGTRAP { 0 } else { sig as u64 };
        if unsafe {
            libc::ptrace(
                PTRACE_CONT,
                pid,
                std::ptr::null_mut::<libc::c_void>(),
                forward as *mut libc::c_void,
            )
        } == -1
        {
            return Err(PlatformError::os(
                "continue while waiting for SIGSTOP",
                std::io::Error::last_os_error().to_string(),
            ));
        }
    }
}

fn wait_for_stop(pid: libc::pid_t, deadline: Instant) -> Result<i32, PlatformError> {
    loop {
        let mut status: libc::c_int = 0;
        let waited = unsafe { libc::waitpid(pid, &mut status, libc::WNOHANG) };
        if waited == -1 {
            let err = std::io::Error::last_os_error();
            if err.raw_os_error() == Some(libc::EINTR) {
                continue;
            }
            return Err(PlatformError::os(
                "wait for target process",
                err.to_string(),
            ));
        }
        if waited == 0 {
            if Instant::now() >= deadline {
                // Stop the hung tracee and briefly wait for SIGSTOP before returning so
                // PtraceGuard::drop detaches from a stopped thread rather than failing ESRCH.
                unsafe {
                    let _ = libc::kill(pid, libc::SIGSTOP);
                }
                let stop_deadline = Instant::now() + Duration::from_millis(500);
                while Instant::now() < stop_deadline {
                    let mut st: libc::c_int = 0;
                    let w = unsafe { libc::waitpid(pid, &mut st, libc::WNOHANG) };
                    if w == -1 {
                        if std::io::Error::last_os_error().raw_os_error() == Some(libc::EINTR) {
                            continue;
                        }
                        break;
                    }
                    if w == pid {
                        if libc::WIFEXITED(st) || libc::WIFSIGNALED(st) {
                            break;
                        }
                        if libc::WIFSTOPPED(st) {
                            let sig = libc::WSTOPSIG(st);
                            if sig == libc::SIGSTOP {
                                break;
                            }
                            let forward = if sig == libc::SIGTRAP { 0 } else { sig };
                            unsafe {
                                let _ = libc::ptrace(
                                    PTRACE_CONT,
                                    pid,
                                    std::ptr::null_mut::<libc::c_void>(),
                                    forward as *mut libc::c_void,
                                );
                            }
                        }
                        continue;
                    }
                    std::thread::sleep(Duration::from_millis(2));
                }
                return Err(PlatformError::os(
                    "wait for target process",
                    "timed out waiting for target JVM to stop",
                ));
            }
            std::thread::sleep(Duration::from_millis(2));
            continue;
        }
        if libc::WIFEXITED(status) || libc::WIFSIGNALED(status) {
            return Err(PlatformError::os(
                "wait for target process",
                "target exited during injection",
            ));
        }
        if libc::WIFSTOPPED(status) {
            return Ok(libc::WSTOPSIG(status));
        }
    }
}

fn get_regs(pid: libc::pid_t) -> Result<libc::user_regs_struct, PlatformError> {
    let mut regs: libc::user_regs_struct = unsafe { std::mem::zeroed() };
    if unsafe {
        libc::ptrace(
            PTRACE_GETREGS,
            pid,
            std::ptr::null_mut::<libc::c_void>(),
            &mut regs as *mut libc::user_regs_struct as *mut libc::c_void,
        )
    } == -1
    {
        return Err(PlatformError::os(
            "read target registers",
            std::io::Error::last_os_error().to_string(),
        ));
    }
    Ok(regs)
}

fn set_regs(pid: libc::pid_t, regs: &libc::user_regs_struct) -> Result<(), PlatformError> {
    if unsafe {
        libc::ptrace(
            PTRACE_SETREGS,
            pid,
            std::ptr::null_mut::<libc::c_void>(),
            regs as *const libc::user_regs_struct as *mut libc::c_void,
        )
    } == -1
    {
        return Err(PlatformError::os(
            "write target registers",
            std::io::Error::last_os_error().to_string(),
        ));
    }
    Ok(())
}

fn call_remote(
    pid: libc::pid_t,
    orig: &libc::user_regs_struct,
    func: u64,
    args: [u64; 6],
) -> Result<u64, PlatformError> {
    let mut regs = *orig;
    // Respect x86_64 System V 128-byte red zone and 16-byte alignment before call.
    let sp = (orig.rsp.saturating_sub(128) & !0xfu64).saturating_sub(8);
    write_memory(pid, sp, &0u64.to_ne_bytes())?;

    regs.rsp = sp;
    regs.rip = func;
    regs.rdi = args[0];
    regs.rsi = args[1];
    regs.rdx = args[2];
    regs.rcx = args[3];
    regs.r8 = args[4];
    regs.r9 = args[5];
    regs.orig_rax = u64::MAX; // do not restart an interrupted syscall
    set_regs(pid, &regs)?;

    let deadline = Instant::now() + REMOTE_CALL_TIMEOUT;
    let mut deliver_sig: u64 = 0;
    loop {
        if unsafe {
            libc::ptrace(
                PTRACE_CONT,
                pid,
                std::ptr::null_mut::<libc::c_void>(),
                deliver_sig as *mut libc::c_void,
            )
        } == -1
        {
            return Err(PlatformError::os(
                "continue target process",
                std::io::Error::last_os_error().to_string(),
            ));
        }
        let sig = wait_for_stop(pid, deadline)?;
        let cur = get_regs(pid)?;
        if (sig == libc::SIGSEGV || sig == libc::SIGTRAP) && cur.rip == 0 {
            return Ok(cur.rax);
        }
        if sig == libc::SIGSEGV
            || sig == libc::SIGILL
            || sig == libc::SIGBUS
            || sig == libc::SIGABRT
        {
            return Err(PlatformError::os(
                "remote call faulted",
                format!(
                    "target raised signal {sig} at rip={:#x} while calling {func:#x}",
                    cur.rip
                ),
            ));
        }
        // Never forward SIGSTOP into the tracee during a remote call.
        deliver_sig = if sig == libc::SIGSTOP || sig == libc::SIGTRAP {
            0
        } else {
            sig as u64
        };
    }
}

fn write_memory(pid: libc::pid_t, addr: u64, data: &[u8]) -> Result<(), PlatformError> {
    if data.is_empty() {
        return Ok(());
    }
    let local = libc::iovec {
        iov_base: data.as_ptr() as *mut libc::c_void,
        iov_len: data.len(),
    };
    let remote = libc::iovec {
        iov_base: addr as *mut libc::c_void,
        iov_len: data.len(),
    };
    let written = unsafe { libc::process_vm_writev(pid, &local, 1, &remote, 1, 0) };
    if written == data.len() as isize {
        return Ok(());
    }
    // Fallback to PTRACE_POKEDATA for kernels/policies disallowing process_vm_writev.
    let mut offset = 0usize;
    while offset < data.len() {
        let word_addr = (addr + offset as u64) as *mut libc::c_void;
        let remain = data.len() - offset;
        let word: libc::c_long = if remain >= std::mem::size_of::<libc::c_long>() {
            let mut bytes = [0u8; 8];
            bytes.copy_from_slice(&data[offset..offset + 8]);
            libc::c_long::from_ne_bytes(bytes)
        } else {
            unsafe { *libc::__errno_location() = 0 };
            let existing = unsafe {
                libc::ptrace(
                    PTRACE_PEEKDATA,
                    pid,
                    word_addr,
                    std::ptr::null_mut::<libc::c_void>(),
                )
            };
            let errno = unsafe { *libc::__errno_location() };
            if existing == -1 && errno != 0 {
                return Err(PlatformError::os(
                    "read target word",
                    std::io::Error::from_raw_os_error(errno).to_string(),
                ));
            }
            let mut bytes = existing.to_ne_bytes();
            bytes[..remain].copy_from_slice(&data[offset..]);
            libc::c_long::from_ne_bytes(bytes)
        };
        if unsafe { libc::ptrace(PTRACE_POKEDATA, pid, word_addr, word as *mut libc::c_void) } == -1
        {
            return Err(PlatformError::os(
                "write target memory",
                std::io::Error::last_os_error().to_string(),
            ));
        }
        offset += 8;
    }
    Ok(())
}

fn read_c_string(pid: libc::pid_t, addr: u64, max_len: usize) -> Result<String, PlatformError> {
    let mut out = vec![0u8; max_len];
    let local = libc::iovec {
        iov_base: out.as_mut_ptr() as *mut libc::c_void,
        iov_len: max_len,
    };
    let remote = libc::iovec {
        iov_base: addr as *mut libc::c_void,
        iov_len: max_len,
    };
    let read = unsafe { libc::process_vm_readv(pid, &local, 1, &remote, 1, 0) };
    if read <= 0 {
        let mut got = 0usize;
        while got + 8 <= max_len {
            unsafe { *libc::__errno_location() = 0 };
            let word = unsafe {
                libc::ptrace(
                    PTRACE_PEEKDATA,
                    pid,
                    (addr + got as u64) as *mut libc::c_void,
                    std::ptr::null_mut::<libc::c_void>(),
                )
            };
            let errno = unsafe { *libc::__errno_location() };
            if word == -1 && errno != 0 {
                break;
            }
            out[got..got + 8].copy_from_slice(&word.to_ne_bytes());
            if out[got..got + 8].contains(&0) {
                break;
            }
            got += 8;
        }
    }
    let nul = out.iter().position(|&b| b == 0).unwrap_or(out.len());
    Ok(String::from_utf8_lossy(&out[..nul]).into_owned())
}

fn resolve_remote_symbols(pid: u32) -> Result<RemoteSymbols, PlatformError> {
    let maps = fs::read_to_string(format!("/proc/{pid}/maps"))
        .map_err(|err| PlatformError::os("read target memory map", err.to_string()))?;

    let libc_region = find_library_region(&maps, "libc.so")
        .or_else(|| find_library_region(&maps, "libc-"))
        .ok_or_else(|| PlatformError::os("locate target libc", "libc not mapped in target JVM"))?;
    let libc_bytes = read_mapped_elf(pid, &libc_region.path)?;
    let libc_bias = elf_load_bias(&libc_bytes, &libc_region)?;

    let mmap = find_elf_symbol(&libc_bytes, "mmap")
        .map(|v| libc_bias.wrapping_add(v))
        .ok_or_else(|| PlatformError::os("resolve mmap", "mmap symbol missing in target libc"))?;
    let munmap = find_elf_symbol(&libc_bytes, "munmap")
        .map(|v| libc_bias.wrapping_add(v))
        .ok_or_else(|| {
            PlatformError::os("resolve munmap", "munmap symbol missing in target libc")
        })?;

    let base_dlopen_flags = (libc::RTLD_NOW | libc::RTLD_LOCAL) as u64;
    if let Some(dlopen_off) = find_elf_symbol(&libc_bytes, "dlopen") {
        let dlerror = find_elf_symbol(&libc_bytes, "dlerror").map(|v| libc_bias.wrapping_add(v));
        return Ok(RemoteSymbols {
            mmap,
            munmap,
            dlopen: libc_bias.wrapping_add(dlopen_off),
            dlopen_flags: base_dlopen_flags,
            dlerror,
        });
    }

    if let Some(libdl_region) =
        find_library_region(&maps, "libdl.so").or_else(|| find_library_region(&maps, "libdl-"))
    {
        let libdl_bytes = read_mapped_elf(pid, &libdl_region.path)?;
        let libdl_bias = elf_load_bias(&libdl_bytes, &libdl_region)?;
        if let Some(dlopen_off) = find_elf_symbol(&libdl_bytes, "dlopen") {
            let dlerror =
                find_elf_symbol(&libdl_bytes, "dlerror").map(|v| libdl_bias.wrapping_add(v));
            return Ok(RemoteSymbols {
                mmap,
                munmap,
                dlopen: libdl_bias.wrapping_add(dlopen_off),
                dlopen_flags: base_dlopen_flags,
                dlerror,
            });
        }
    }

    if let Some(legacy_dlopen) = find_elf_symbol(&libc_bytes, "__libc_dlopen_mode") {
        return Ok(RemoteSymbols {
            mmap,
            munmap,
            dlopen: libc_bias.wrapping_add(legacy_dlopen),
            dlopen_flags: base_dlopen_flags | RTLD_DLOPEN_FLAG,
            dlerror: None,
        });
    }

    Err(PlatformError::os(
        "resolve dlopen",
        "neither dlopen nor __libc_dlopen_mode found in target libc/libdl",
    ))
}

fn matches_soname(base: &str, needle: &str) -> bool {
    if let Some(rest) = base.strip_prefix(needle) {
        if needle.ends_with('-') {
            return rest.bytes().next().is_some_and(|b| b.is_ascii_digit());
        }
        return rest.is_empty() || rest.starts_with('.');
    }
    false
}

fn find_library_region(maps: &str, needle: &str) -> Option<MappedRegion> {
    let mut best: Option<MappedRegion> = None;
    for line in maps.lines() {
        let mut fields = line.split_ascii_whitespace();
        let range = fields.next()?;
        let _perms = fields.next()?;
        let offset_str = fields.next()?;
        let _dev = fields.next()?;
        let _inode = fields.next()?;
        let path = match fields.next() {
            Some(p) if p.starts_with('/') && !line.ends_with(" (deleted)") => p,
            _ => continue,
        };
        let base = Path::new(path).file_name()?.to_str()?;
        if !matches_soname(base, needle) {
            continue;
        }
        let (start_str, _) = range.split_once('-')?;
        let start = u64::from_str_radix(start_str, 16).ok()?;
        let offset = u64::from_str_radix(offset_str, 16).ok()?;
        let candidate = MappedRegion {
            start,
            offset,
            path: path.to_owned(),
        };
        if offset == 0 {
            return Some(candidate);
        }
        if best.is_none() || start < best.as_ref().map_or(u64::MAX, |r| r.start) {
            best = Some(candidate);
        }
    }
    best
}

fn read_mapped_elf(pid: u32, path: &str) -> Result<Vec<u8>, PlatformError> {
    let root_path = format!("/proc/{pid}/root{path}");
    fs::read(&root_path)
        .or_else(|_| fs::read(path))
        .map_err(|err| PlatformError::os("read target ELF", format!("{path}: {err}")))
}

fn read_u16(bytes: &[u8], off: usize) -> Option<u16> {
    Some(u16::from_le_bytes(
        bytes.get(off..off + 2)?.try_into().ok()?,
    ))
}
fn read_u32(bytes: &[u8], off: usize) -> Option<u32> {
    Some(u32::from_le_bytes(
        bytes.get(off..off + 4)?.try_into().ok()?,
    ))
}
fn read_u64(bytes: &[u8], off: usize) -> Option<u64> {
    Some(u64::from_le_bytes(
        bytes.get(off..off + 8)?.try_into().ok()?,
    ))
}

fn elf_load_bias(bytes: &[u8], region: &MappedRegion) -> Result<u64, PlatformError> {
    if bytes.len() < 64 || &bytes[0..4] != ELF_MAGIC || bytes[4] != ELFCLASS64 {
        return Err(PlatformError::os(
            "parse target ELF",
            "not a 64-bit ELF object",
        ));
    }
    let e_phoff =
        read_u64(bytes, 32).ok_or_else(|| PlatformError::os("parse ELF", "e_phoff"))? as usize;
    let e_phentsize =
        read_u16(bytes, 54).ok_or_else(|| PlatformError::os("parse ELF", "e_phentsize"))? as usize;
    let e_phnum =
        read_u16(bytes, 56).ok_or_else(|| PlatformError::os("parse ELF", "e_phnum"))? as usize;

    for i in 0..e_phnum {
        let ph = e_phoff + i * e_phentsize;
        if read_u32(bytes, ph) != Some(PT_LOAD) {
            continue;
        }
        let p_offset = read_u64(bytes, ph + 8).unwrap_or(0);
        let p_vaddr = read_u64(bytes, ph + 16).unwrap_or(0);
        let p_filesz = read_u64(bytes, ph + 32).unwrap_or(0);
        if region.offset >= p_offset && region.offset < p_offset.saturating_add(p_filesz.max(1)) {
            return Ok(region
                .start
                .wrapping_sub(region.offset.wrapping_sub(p_offset).wrapping_add(p_vaddr)));
        }
    }
    Ok(region.start.wrapping_sub(region.offset))
}

fn find_elf_symbol(bytes: &[u8], name: &str) -> Option<u64> {
    if bytes.len() < 64 || &bytes[0..4] != ELF_MAGIC || bytes[4] != ELFCLASS64 {
        return None;
    }
    let e_shoff = read_u64(bytes, 40)? as usize;
    let e_shentsize = read_u16(bytes, 58)? as usize;
    let e_shnum = read_u16(bytes, 60)? as usize;
    if e_shoff == 0 || e_shentsize < 64 {
        return None;
    }

    for i in 0..e_shnum {
        let sh = e_shoff + i * e_shentsize;
        if read_u32(bytes, sh + 4)? != SHT_DYNSYM {
            continue;
        }
        let sym_off = read_u64(bytes, sh + 24)? as usize;
        let sym_size = read_u64(bytes, sh + 32)? as usize;
        let str_idx = read_u32(bytes, sh + 40)? as usize;
        let entsize = read_u64(bytes, sh + 56)? as usize;
        if entsize < 24 || str_idx >= e_shnum {
            continue;
        }
        let str_sh = e_shoff + str_idx * e_shentsize;
        let str_off = read_u64(bytes, str_sh + 24)? as usize;
        let str_size = read_u64(bytes, str_sh + 32)? as usize;
        let strtab = bytes.get(str_off..str_off.checked_add(str_size)?)?;

        let count = sym_size / entsize;
        for j in 0..count {
            let entry = sym_off + j * entsize;
            let st_name = read_u32(bytes, entry)? as usize;
            let st_info = *bytes.get(entry + 4)?;
            let st_shndx = read_u16(bytes, entry + 6)?;
            let st_value = read_u64(bytes, entry + 8)?;
            if st_shndx == 0 || st_value == 0 || (st_info & 0x0f) == STT_GNU_IFUNC {
                continue;
            }
            let tail = strtab.get(st_name..)?;
            let nul = tail.iter().position(|&b| b == 0)?;
            if tail[..nul] == *name.as_bytes() {
                return Some(st_value);
            }
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn resolves_live_libc_symbols_for_self() {
        let syms = resolve_remote_symbols(std::process::id()).expect("resolve libc symbols");
        assert_ne!(syms.mmap, 0);
        assert_ne!(syms.munmap, 0);
        assert_ne!(syms.dlopen, 0);
    }

    #[test]
    fn shell_quote_handles_plain_and_spaced_paths() {
        assert_eq!(shell_quote("/opt/aoko/Aoko"), "/opt/aoko/Aoko");
        assert_eq!(
            shell_quote("/home/u/Aoko (1)/Aoko"),
            "'/home/u/Aoko (1)/Aoko'"
        );
        assert_eq!(shell_quote("/tmp/a'b/Aoko"), "'/tmp/a'\\''b/Aoko'");
    }
}
