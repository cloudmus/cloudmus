//! The AppImage's AppRun. A static binary, so that it runs (and can say what
//! went wrong) on a machine where bash, glibc or any other library the app
//! needs is missing or too old.
//!
//! It prepares the environment, runs `usr/bin/cloudmus-qt` as a child, and
//! cleans up after it. Why a child and not exec: the backend manifests it
//! writes hold this run's mount path, which is gone once the AppImage exits,
//! and would shadow a dev build's backends until removed.
//!
//! Failures reach Sentry from here in two cases the app can't cover itself:
//! it died before installing its crash reporter (the dynamic linker, Qt's
//! platform plugin, a library's constructor), and it crashed, but may not be
//! started again soon enough for the SDK to send the report it stored.

mod child;
mod display;
mod env_setup;
mod log;
mod report;
mod sentry;

use child::Exit;
use log::debug;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::ExitCode;

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    let Some(appdir) = fs::read_link("/proc/self/exe").ok().and_then(|exe| exe.parent().map(Path::to_path_buf)) else {
        eprintln!("cloudmus-apprun: can't find out where the AppImage is mounted");
        return ExitCode::from(127);
    };
    log::enable(args.iter().any(|a| a == "--debug") || std::env::var_os("CLOUDMUS_QT_DEBUG").is_some_and(|v| !v.is_empty()));
    let dirs = env_setup::Dirs::from_env();
    let appimage = std::env::var_os("APPIMAGE");
    debug!("version {}, mounted at {}, APPIMAGE {:?}", env!("CARGO_PKG_VERSION"), appdir.display(), appimage);
    debug!("config {}, cache {}, data {}, state {}", dirs.config.display(), dirs.cache.display(), dirs.data.display(), dirs.state.display());

    let mut prepared = env_setup::prepare(&appdir, &dirs, appimage.as_ref());
    display::wait_for_wayland(&args, &mut prepared.env);
    // The app removes it once its crash reporter is up; still there after the
    // app has exited, it never got that far. Without a marker we can't tell.
    let marker = create_marker();
    debug!("startup marker: {:?}", marker);

    let outcome = child::run(&appdir.join("usr/bin/cloudmus-qt"), &args, &prepared.env, marker.as_deref());

    let failed = outcome.exit != Some(Exit::Code(0));
    let stopped_by_user = outcome.exit.is_some_and(report::is_user_stop);
    debug!(
        "cloudmus-qt finished: {:?}, failed {failed}, stopped by the user {stopped_by_user}, marker {}",
        outcome.exit,
        if marker.as_deref().is_some_and(Path::exists) { "still there: never got to its crash reporter" } else { "gone" }
    );
    if failed && !stopped_by_user {
        // Always say what was seen and what is done about it: this is the
        // only place that shows why a report did or did not go out.
        if let Some(exit) = outcome.exit {
            eprintln!("cloudmus-apprun: cloudmus-qt {}", report::describe_exit(exit));
        }
        if !display::has_display(&prepared.env) {
            eprintln!("cloudmus-apprun: no graphical session (neither WAYLAND_DISPLAY nor DISPLAY is set)");
        }
        let at_login = display::launched_at_login(&args);
        let never_started = marker.as_deref().is_some_and(Path::exists);
        let not_ours = never_started.then(|| report::environment_failure(&outcome, &prepared.env, at_login)).flatten();
        match not_ours.map_or_else(|| report::Reporter::new(&appdir, &dirs), Err) {
            Err(reason) => eprintln!("cloudmus-apprun: not reporting: {reason}"),
            Ok(reporter) => match marker.as_deref() {
                Some(marker) if marker.exists() => {
                    reporter.startup_failure(&appdir, &outcome, &prepared.env, at_login)
                }
                Some(_) => reporter.stored_crashes(&dirs.app_state().join("crashes/sentry")),
                None => eprintln!("cloudmus-apprun: not reporting: no startup marker, can't tell how far the app got"),
            },
        }
    }

    debug!("removing {} backend manifest(s)", prepared.manifests.len());
    for manifest in &prepared.manifests {
        let _ = fs::remove_file(manifest);
    }
    if let Some(marker) = &marker {
        let _ = fs::remove_file(marker);
    }

    if let Some(e) = &outcome.spawn_error {
        eprintln!("cloudmus-apprun: can't run cloudmus-qt: {e}");
        return ExitCode::from(if e.kind() == std::io::ErrorKind::NotFound { 127 } else { 126 });
    }
    // The shell convention: 128 + the signal.
    ExitCode::from(outcome.exit.map_or(1, |e| e.shell_code()).clamp(0, 255) as u8)
}

fn create_marker() -> Option<PathBuf> {
    let dir = match std::env::var_os("XDG_RUNTIME_DIR") {
        Some(dir) if Path::new(&dir).is_dir() => PathBuf::from(dir),
        _ => std::env::temp_dir(),
    };
    let path = dir.join(format!("cloudmus-startup-{}", std::process::id()));
    let _ = fs::remove_file(&path);
    fs::OpenOptions::new().write(true).create_new(true).open(&path).ok()?;
    Some(path)
}
