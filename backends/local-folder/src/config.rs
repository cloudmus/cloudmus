use serde_json::{json, Map, Value};
use std::env;
use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::sync::RwLock;

pub const MUSIC_ENV: &str = "CLOUDMUS_LOCAL_FOLDER_MUSIC_DIR";
pub const DESCRIPTION: &str = "Each folder in it becomes a playlist.";

fn env_path(key: &str) -> Option<PathBuf> {
    env::var_os(key)
        .filter(|value| !value.is_empty())
        .map(PathBuf::from)
}

fn home() -> PathBuf {
    env::home_dir().unwrap_or_default()
}

fn expand(path: &str) -> PathBuf {
    if path == "~" {
        home()
    } else if let Some(rest) = path.strip_prefix("~/").or_else(|| path.strip_prefix("~\\")) {
        home().join(rest)
    } else {
        PathBuf::from(path)
    }
}

enum Storage {
    Config,
    Cache,
}

fn storage_home(
    storage: Storage,
    target_os: &str,
    read_env_path: impl FnOnce(&str) -> Option<PathBuf>,
) -> PathBuf {
    let (variable, default) = match (storage, target_os) {
        (Storage::Config, "windows") => ("APPDATA", "AppData/Roaming"),
        (Storage::Cache, "windows") => ("LOCALAPPDATA", "AppData/Local"),
        (Storage::Config, "macos") => ("XDG_CONFIG_HOME", "Library/Application Support"),
        (Storage::Cache, "macos") => ("XDG_CACHE_HOME", "Library/Caches"),
        (Storage::Config, _) => ("XDG_CONFIG_HOME", ".config"),
        (Storage::Cache, _) => ("XDG_CACHE_HOME", ".cache"),
    };
    read_env_path(variable).unwrap_or_else(|| home().join(default))
}

pub fn config_file() -> PathBuf {
    storage_home(Storage::Config, env::consts::OS, env_path)
        .join("cloudmus/backends/local-folder/config.json")
}

pub fn cover_dir() -> PathBuf {
    storage_home(Storage::Cache, env::consts::OS, env_path)
        .join("cloudmus/backends/local-folder/covers")
}

#[cfg(windows)]
fn windows_music() -> Option<PathBuf> {
    use std::{ffi::OsString, os::windows::ffi::OsStringExt, ptr};
    use windows_sys::Win32::{
        System::Com::CoTaskMemFree,
        UI::Shell::{FOLDERID_Music, SHGetKnownFolderPath},
    };
    unsafe {
        let mut result = ptr::null_mut();
        if SHGetKnownFolderPath(&FOLDERID_Music, 0, ptr::null_mut(), &mut result) < 0
            || result.is_null()
        {
            return None;
        }
        let len = (0..).take_while(|&i| *result.add(i) != 0).count();
        let path = OsString::from_wide(std::slice::from_raw_parts(result, len));
        CoTaskMemFree(result.cast());
        Some(path.into())
    }
}

fn default_music() -> PathBuf {
    #[cfg(windows)]
    if let Some(path) = windows_music() {
        return path;
    }
    #[cfg(not(windows))]
    {
        // The XDG music-folder setting still lives in the XDG config directory.
        let config = env_path("XDG_CONFIG_HOME").unwrap_or_else(|| home().join(".config"));
        if let Ok(contents) = fs::read_to_string(config.join("user-dirs.dirs")) {
            for value in contents
                .lines()
                .filter_map(|line| line.trim().strip_prefix("XDG_MUSIC_DIR="))
            {
                let value = value.trim().trim_matches('"');
                let path = match value.strip_prefix("$HOME/") {
                    Some(suffix) => home().join(suffix),
                    None => PathBuf::from(value),
                };
                if path.is_absolute() && path != home() {
                    return path;
                }
            }
        }
    }
    home().join("Music")
}

fn load(path: &Path) -> io::Result<Map<String, Value>> {
    match fs::read(path) {
        Ok(bytes) => Ok(serde_json::from_slice(&bytes)?),
        Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(Map::new()),
        Err(error) => Err(error),
    }
}

fn configured_music(config: &Map<String, Value>) -> Option<&str> {
    config
        .get("settings")
        .and_then(|settings| settings.get("musicDir"))
        .or_else(|| config.get("musicDir"))
        .and_then(Value::as_str)
}

// The file the front's last media.setLibrary named: the media library its
// platform keeps (docs/protocol.md §7.10). None on a front without one.
static HOST_LIBRARY: RwLock<Option<PathBuf>> = RwLock::new(None);

pub fn host_library() -> Option<PathBuf> {
    HOST_LIBRARY.read().unwrap().clone()
}

pub fn set_host_library(path: PathBuf) {
    *HOST_LIBRARY.write().unwrap() = Some(path);
}

/// Whether to show everything in the host's library, not only what the app
/// saved: the scope media/wanted asks for.
pub fn device_music() -> bool {
    device_music_choice().unwrap_or(false)
}

/// The user's answer on Device music; None until they've given one, while
/// the Wave and Device music ask for it (Playlist.offer).
pub fn device_music_choice() -> Option<bool> {
    load(&config_file())
        .ok()
        .and_then(|config| config.get("settings")?.get("deviceMusic")?.as_bool())
}

pub fn music_root() -> Option<PathBuf> {
    if let Some(value) = env_path(MUSIC_ENV) {
        return Some(expand(&value.to_string_lossy()));
    }
    let config = load(&config_file()).unwrap_or_default();
    if let Some(path) = configured_music(&config).filter(|path| !path.is_empty()) {
        return Some(expand(path));
    }
    host_library().is_none().then(default_music)
}

/// The music folder's default: the platform's own, unless the front's media
/// library stands for it (as MediaStore does for Android's Music folder).
fn default_root() -> String {
    if host_library().is_some() {
        String::new()
    } else {
        default_music().to_string_lossy().into_owned()
    }
}

// The same fields on every platform; only Device music needs a host library.
pub fn describe(tr: impl Fn(&str) -> String) -> Value {
    let default = default_root();
    let config = load(&config_file()).unwrap_or_default();
    let mut fields = vec![json!({
        "key": "musicDir", "type": "path", "pathKind": "directory", "group": "library",
        "label": tr("Music folder"), "description": tr(DESCRIPTION),
        "default": default, "value": configured_music(&config).unwrap_or(&default)
    })];
    if host_library().is_some() {
        fields.push(json!({
            "key": "deviceMusic", "type": "boolean", "group": "library",
            "label": tr("Device music"),
            "description": tr("Music from other apps on this device."),
            "default": false, "value": device_music()
        }));
    }
    json!({
        "groups": [{"id": "library", "title": tr("Library")}],
        "fields": fields
    })
}

pub fn update(
    values: &Map<String, Value>,
    tr: impl Fn(&str) -> String,
) -> Result<(), (String, String)> {
    for (key, value) in values {
        if key == "deviceMusic" {
            if !value.is_boolean() {
                return Err((key.clone(), tr("expected true or false")));
            }
            continue;
        }
        if key != "musicDir" {
            return Err((key.clone(), tr("unknown setting")));
        }
        let text = value
            .as_str()
            .ok_or_else(|| (key.clone(), tr("expected text")))?;
        if !text.is_empty() {
            let path = expand(text);
            if !path.is_absolute() {
                return Err((
                    key.clone(),
                    tr("Enter an absolute path to a readable folder."),
                ));
            }
            // Read, not only looked at: on Android a folder can be there
            // and still be closed to the app.
            fs::read_dir(&path).map_err(|error| {
                eprintln!("local-folder: read_dir {}: {error}", path.display());
                if error.kind() == io::ErrorKind::NotFound {
                    (key.clone(), tr("no such folder"))
                } else {
                    (key.clone(), format!("{}: {error}", path.display()))
                }
            })?;
        }
    }

    let path = config_file();
    let parent = path.parent().expect("config path has a parent");
    let mut config = load(&path).map_err(|error| ("musicDir".into(), error.to_string()))?;
    let mut settings = config
        .remove("settings")
        .and_then(|v| v.as_object().cloned())
        .unwrap_or_default();
    if let Some(legacy) = config.remove("musicDir") {
        settings.entry("musicDir").or_insert(legacy);
    }
    if let Some(value) = values.get("musicDir") {
        if value.as_str() == Some(default_root().as_str()) {
            settings.remove("musicDir");
        } else {
            settings.insert("musicDir".into(), value.clone());
        }
    }
    // Off is kept too: it's an answer, and the question isn't asked again.
    if let Some(value @ Value::Bool(_)) = values.get("deviceMusic") {
        settings.insert("deviceMusic".into(), value.clone());
    }
    config.insert("settings".into(), Value::Object(settings));
    let write = || -> io::Result<()> {
        fs::create_dir_all(parent)?;
        let mut file = tempfile::NamedTempFile::new_in(parent)?;
        serde_json::to_writer_pretty(&mut file, &config)?;
        file.write_all(b"\n")?;
        file.persist(&path)?;
        Ok(())
    };
    write().map_err(|error| ("musicDir".into(), error.to_string()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn storage_home_uses_platform_defaults() {
        for (target_os, config, cache) in [
            ("macos", "Library/Application Support", "Library/Caches"),
            ("linux", ".config", ".cache"),
            ("windows", "AppData/Roaming", "AppData/Local"),
        ] {
            assert_eq!(
                storage_home(Storage::Config, target_os, |_| None),
                home().join(config)
            );
            assert_eq!(
                storage_home(Storage::Cache, target_os, |_| None),
                home().join(cache)
            );
        }
    }

    #[test]
    fn xdg_overrides_storage_defaults() {
        for target_os in ["macos", "linux"] {
            let overrides = |key: &str| match key {
                "XDG_CONFIG_HOME" => Some(PathBuf::from("custom-config")),
                "XDG_CACHE_HOME" => Some(PathBuf::from("custom-cache")),
                _ => None,
            };
            assert_eq!(
                storage_home(Storage::Config, target_os, overrides),
                PathBuf::from("custom-config")
            );
            assert_eq!(
                storage_home(Storage::Cache, target_os, overrides),
                PathBuf::from("custom-cache")
            );
        }
    }
}
