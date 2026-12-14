use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::fs;
use std::hash::{DefaultHasher, Hash, Hasher};
use std::io::Write;
use std::path::{Component, Path, PathBuf};

use serde_json::{json, Value};
use url::Url;

use crate::{config, metadata};

const ROOT: &str = "__root__";
// A double slash cannot occur in a folder id.
const ALBUM_PREFIX: &str = "@album//";
const ARTIST_PREFIX: &str = "@artist/";

fn playlist_folder_id(id: String) -> String {
    if id.starts_with(ARTIST_PREFIX) {
        format!("@folder//{id}")
    } else {
        id
    }
}

// A folder of tracks, listed as a playlist with everything under it.
struct Playlist {
    title: String,
    // The playlist it's listed under (Playlist.parentId); none at the top.
    parent: Option<String>,
    // Where it's listed among the others: its group, then its path.
    order: (u8, String),
    // Its tracks can be deleted with it (catalog.deletePlaylist).
    deletable: bool,
    // A glyph for its generated cover (Playlist.coverIcon).
    icon: Option<&'static str>,
    tracks: Vec<Track>,
}

#[derive(Clone)]
pub(crate) enum Track {
    // `root`: the folder it was found under, which deleting it never empties
    // away. `size`: the file's, in bytes.
    File { id: String, path: PathBuf, root: PathBuf, size: u64 },
    Media(Value),
}

struct Library {
    playlists: BTreeMap<String, Playlist>,
    seen: HashSet<PathBuf>,
}

// The groups of the top level, in the order they're listed.
const MUSIC_FOLDER: u8 = 0;
const SAVED: u8 = 1;
const DEVICE: u8 = 2;
// The host's music besides the app's own (add_host).
const HOST_DEVICE_ID: &str = "@android/device-media";

fn relative_id(path: &Path) -> Option<String> {
    path.components()
        .map(|part| match part {
            Component::Normal(text) => text.to_str(),
            _ => None,
        })
        .collect::<Option<Vec<_>>>()
        .map(|parts| parts.join("/"))
}

fn entries(path: &Path) -> Vec<PathBuf> {
    match fs::read_dir(path) {
        Ok(entries) => {
            let mut paths: Vec<_> = entries
                .filter_map(Result::ok)
                .map(|entry| entry.path())
                .collect();
            paths.sort();
            paths
        }
        Err(error) => {
            if error.kind() != std::io::ErrorKind::NotFound {
                eprintln!("local-folder: read_dir {}: {error}", path.display());
            }
            Vec::new()
        }
    }
}

impl Library {
    fn new(tr: impl Fn(&str) -> String) -> Self {
        let mut library = Self {
            playlists: BTreeMap::new(),
            seen: HashSet::new(),
        };
        let host = config::host_library().and_then(|index| match fs::read(&index) {
            Ok(bytes) => serde_json::from_slice::<Value>(&bytes)
                .map_err(|error| eprintln!("local-folder: read the host's media library: {error}"))
                .ok(),
            Err(_) => None,
        });
        if let Some(root) = config::music_root() {
            let tracks = library.scan(&root, "");
            // With the device's own library beside it, it's one folder among
            // others: named as such.
            let title = match (&host, root.file_name().and_then(|name| name.to_str())) {
                (Some(_), Some(name)) => name.to_owned(),
                _ => tr("All music"),
            };
            library.add_tree(MUSIC_FOLDER, ROOT, title, "", false, None, tracks);
        }
        if let Some(data) = host {
            library.add_host(&data, tr);
        }
        library
    }

    // Every audio file under `root`, with the folders it's in, below `root`.
    fn scan(&mut self, root: &Path, prefix: &str) -> Vec<(Vec<String>, Track)> {
        let Ok(canonical) = fs::canonicalize(root) else {
            return Vec::new();
        };
        let mut found = Vec::new();
        let mut directories = vec![(root.to_path_buf(), Vec::new())];
        while let Some((directory, folders)) = directories.pop() {
            if !fs::canonicalize(&directory).is_ok_and(|path| path.starts_with(&canonical)) {
                continue;
            }
            for entry in entries(&directory) {
                // A link to a folder isn't followed: it could lead out, or round.
                if entry
                    .symlink_metadata()
                    .is_ok_and(|metadata| metadata.is_dir())
                {
                    let Some(name) = entry.file_name().and_then(|name| name.to_str()) else {
                        continue;
                    };
                    let mut inner: Vec<String> = folders.clone();
                    inner.push(name.to_owned());
                    directories.push((entry, inner));
                } else if let Some(track) = self.file(root, &canonical, prefix, entry) {
                    found.push((folders.clone(), track));
                }
            }
        }
        found
    }

    // A playlist `root_id` with all of `tracks`, and one for each folder
    // they're in, holding what's under it. A folder's id is `root_id`'s
    // children's prefix plus its path: for the music folder, the bare path
    // (its top folders are listed beside it, as they always were); for the
    // others, under their root.
    fn add_tree(
        &mut self,
        group: u8,
        root_id: &str,
        root_title: String,
        folder_prefix: &str,
        nested: bool,
        icon: Option<&'static str>,
        tracks: Vec<(Vec<String>, Track)>,
    ) {
        if tracks.is_empty() {
            return;
        }
        let mut lists: BTreeMap<String, Playlist> = BTreeMap::new();
        for (folders, track) in tracks {
            for depth in 1..=folders.len() {
                let path = folders[..depth].join("/");
                let parent = if depth > 1 {
                    Some(playlist_folder_id(format!("{folder_prefix}{}", folders[..depth - 1].join("/"))))
                } else {
                    nested.then(|| root_id.to_owned())
                };
                lists
                    .entry(playlist_folder_id(format!("{folder_prefix}{path}")))
                    .or_insert_with(|| Playlist {
                        title: folders[depth - 1].clone(),
                        parent,
                        order: (group, path),
                        deletable: true,
                        icon: None,
                        tracks: Vec::new(),
                    })
                    .tracks
                    .push(track.clone());
            }
            lists
                .entry(root_id.to_owned())
                .or_insert_with(|| Playlist {
                    title: root_title.clone(),
                    parent: None,
                    order: (group, String::new()),
                    // The device's own groups can be emptied as a whole; the
                    // music folder's root is the user's own folder, left alone.
                    deletable: nested,
                    icon,
                    tracks: Vec::new(),
                })
                .tracks
                .push(track);
        }
        for (id, mut list) in lists {
            list.tracks.sort_by(|left, right| left.id().cmp(right.id()));
            match self.playlists.get_mut(&id) {
                Some(existing) => existing.tracks.extend(list.tracks),
                None => {
                    self.playlists.insert(id, list);
                }
            }
        }
    }

    // The media library the front's platform keeps (media.setLibrary): the
    // app's own folders, read as files, and its items, played by their uri.
    // What the app saved goes under Saved tracks, by the folders the saving
    // made; the rest of the device's music under Device music, by its folders.
    fn add_host(&mut self, data: &Value, tr: impl Fn(&str) -> String) {
        const SAVED_ID: &str = "@android/saved-media";
        const DEVICE_ID: &str = HOST_DEVICE_ID;
        let mut saved = Vec::new();
        if let Some(roots) = data["folders"].as_array() {
            for root in roots {
                let (Some(id), Some(path)) = (root["id"].as_str(), root["path"].as_str()) else {
                    continue;
                };
                saved.extend(self.scan(Path::new(path), &format!("@android/{id}/")));
            }
        }
        let mut device = Vec::new();
        if let Some(records) = data["items"].as_array() {
            let device_music = config::device_music();
            let mut seen = HashSet::new();
            for record in records {
                let own = record["own"] == true;
                // What the front still lists from before the setting changed.
                if !own && !device_music {
                    continue;
                }
                let (Some(id), Some(uri)) = (record["id"].as_str(), record["uri"].as_str()) else {
                    continue;
                };
                if !id.starts_with("@android/media/")
                    || !uri.starts_with("content://media/")
                    || !seen.insert(id)
                {
                    continue;
                }
                if let Some(path) = record["path"]
                    .as_str()
                    .and_then(|text| fs::canonicalize(text).ok())
                {
                    if self.seen.contains(&path) {
                        continue;
                    }
                }
                let relative = record["relativePath"].as_str().unwrap_or_default();
                let relative = if own {
                    relative.strip_prefix("Music/CloudMus/").unwrap_or_default()
                } else {
                    relative
                };
                let folders = relative
                    .split('/')
                    .filter(|part| !part.is_empty())
                    .map(str::to_owned)
                    .collect();
                let entry = (folders, Track::Media(record.clone()));
                if own {
                    saved.push(entry);
                } else {
                    device.push(entry);
                }
            }
        }
        self.add_tree(SAVED, SAVED_ID, tr("Saved tracks"), &format!("{SAVED_ID}/"), true, Some("saved"), saved);
        self.add_tree(DEVICE, DEVICE_ID, tr("Device music"), &format!("{DEVICE_ID}/"), true, Some("device"), device);
    }

    fn file(
        &mut self,
        root: &Path,
        canonical: &Path,
        prefix: &str,
        entry: PathBuf,
    ) -> Option<Track> {
        metadata::mime(&metadata::extension(&entry))?;
        let resolved = fs::canonicalize(&entry).ok()?;
        if !resolved.starts_with(canonical) {
            return None;
        }
        let size = fs::metadata(&resolved).ok().filter(fs::Metadata::is_file)?.len();
        let id = relative_id(entry.strip_prefix(root).ok()?)?;
        if config::host_library().is_some() && !self.seen.insert(resolved.clone()) {
            return None;
        }
        Some(Track::File {
            id: format!("{prefix}{id}"),
            path: entry,
            root: root.to_path_buf(),
            size,
        })
    }

    // In the order they're listed: each group's root, then its folders, a
    // folder before what's in it.
    fn lists(&self) -> impl Iterator<Item = (&str, &Playlist)> {
        let mut lists: Vec<_> = self.playlists.iter().map(|(id, list)| (id.as_str(), list)).collect();
        lists.sort_by(|left, right| left.1.order.cmp(&right.1.order));
        lists.into_iter()
    }
}

impl Track {
    pub(crate) fn id(&self) -> &str {
        match self {
            Self::File { id, .. } => id,
            Self::Media(value) => value["id"].as_str().unwrap_or_default(),
        }
    }

    // How much its file takes, in bytes; 0 when the host's item doesn't say.
    fn size(&self) -> u64 {
        match self {
            Self::File { size, .. } => *size,
            Self::Media(value) => value["size"].as_u64().unwrap_or_default(),
        }
    }

    fn path(&self) -> Option<&Path> {
        match self {
            Self::File { path, .. } => Some(path),
            Self::Media(record) => record["path"].as_str().filter(|path| !path.is_empty()).map(Path::new),
        }
    }

    fn album_id(&self, info: &metadata::Metadata) -> Option<String> {
        if info.album.is_empty() {
            return None;
        }
        let folder = || {
            self.path()
                .and_then(Path::parent)
                .filter(|path| !path.as_os_str().is_empty())
                .map(|path| path.to_string_lossy().into_owned())
                .unwrap_or_else(|| self.folder())
        };
        let group = if info.album_artist.is_empty() {
            json!(["folder", folder()])
        } else {
            json!(["artist", info.album_artist])
        };
        Some(format!("{ALBUM_PREFIX}{}", json!([info.album, group])))
    }

    fn browse_tags(&self) -> Option<metadata::Metadata> {
        let info = self.path().and_then(metadata::read_cached);
        match self {
            Self::File { .. } => info.map(clean_tags),
            Self::Media(record) => Some(clean_tags(with_media_tags(record, info.unwrap_or_default()))),
        }
    }

    pub(crate) fn track(&self) -> Value {
        let (mut info, cover) = match self {
            Self::File { path, .. } => {
                let mut info = metadata::read(path, true);
                let cover = info.cover.take().and_then(|bytes| cover_url(path, &bytes));
                (info, cover)
            }
            Self::Media(value) => {
                let (info, cover) = media_metadata(value, true);
                (with_media_tags(value, info), cover)
            }
        };
        info.title = title_or_file_name(self, &info.title);
        let info = clean_tags(info);
        let artists = if info.artists.is_empty() {
            json!([{"id": "", "name": "Unknown"}])
        } else {
            json!(info.artists.iter().map(|name| json!({"id": name, "name": name})).collect::<Vec<_>>())
        };
        let mut track = json!({
            "id": self.id(), "title": info.title, "artists": artists,
            "durationMs": info.duration_ms, "deletable": true
        });
        if let Some(id) = self.album_id(&info) {
            track["album"] = json!({"id": id, "title": info.album});
        }
        if let Some(cover) = cover {
            track["coverUrl"] = json!(cover);
        }
        if let Some(codec) = info.codec {
            track["codec"] = json!(codec);
        }
        if let Some(bitrate) = info.bitrate {
            track["bitrateKbps"] = json!(bitrate);
        }
        if let Some(location) = self.location() {
            track["location"] = json!(location);
        }
        track
    }

    // The folders it's in, below where it was found: "Artist/Album".
    pub(crate) fn folder(&self) -> String {
        match self {
            Self::File { path, root, .. } => path
                .parent()
                .and_then(|folder| folder.strip_prefix(root).ok())
                .and_then(relative_id)
                .unwrap_or_default(),
            Self::Media(value) => value["relativePath"]
                .as_str()
                .unwrap_or_default()
                .trim_matches('/')
                .to_owned(),
        }
    }

    // Its first artist, "" if it has none; read from the file's tags.
    pub(crate) fn artist(&self) -> String {
        match self {
            Self::File { path, .. } => metadata::read(path, false)
                .artists
                .into_iter()
                .next()
                .unwrap_or_default(),
            Self::Media(value) => value["artist"]
                .as_str()
                .filter(|name| *name != "<unknown>")
                .unwrap_or_default()
                .to_owned(),
        }
    }

    // Where it's kept, for the user to read (Track.location): the file's
    // path; for the host's item, its path, else the folder it's in.
    fn location(&self) -> Option<String> {
        match self {
            Self::File { path, .. } => Some(path.display().to_string()),
            Self::Media(value) => value["path"]
                .as_str()
                .filter(|path| !path.is_empty())
                .map(str::to_owned)
                .or_else(|| value["relativePath"].as_str().filter(|path| !path.is_empty()).map(str::to_owned)),
        }
    }
}

fn known_tag(value: &str) -> bool {
    !value.trim().is_empty() && value != "<unknown>"
}

fn title_or_file_name(track: &Track, title: &str) -> String {
    if !title.is_empty() {
        return title.to_owned();
    }
    match track {
        Track::File { path, .. } => path
            .file_stem()
            .unwrap_or_default()
            .to_string_lossy()
            .into_owned(),
        Track::Media(_) => title.to_owned(),
    }
}

fn clean_tags(mut info: metadata::Metadata) -> metadata::Metadata {
    info.artists.retain(|name| known_tag(name));
    if !known_tag(&info.album) {
        info.album.clear();
    }
    if !known_tag(&info.album_artist) {
        info.album_artist.clear();
    }
    info
}

fn with_media_tags(record: &Value, mut info: metadata::Metadata) -> metadata::Metadata {
    let text = |key: &str| record[key].as_str().unwrap_or_default();
    info.title = text("title").to_owned();
    if !info.artists.iter().any(|name| known_tag(name)) && known_tag(text("artist")) {
        info.artists.push(text("artist").to_owned());
    }
    if known_tag(text("album")) {
        info.album = text("album").to_owned();
    }
    if let Some(duration) = record["durationMs"].as_u64().filter(|duration| *duration > 0) {
        info.duration_ms = duration;
    }
    info
}

// What the item's file says, where the app may read it: its own files, and,
// with the permission for the device's music, the others' — their pictures
// are in the files, MediaStore doesn't list them.
fn media_metadata(record: &Value, include_cover: bool) -> (metadata::Metadata, Option<String>) {
    let path = record["path"]
        .as_str()
        .map(Path::new)
        .filter(|path| fs::File::open(path).is_ok());
    let mut info = path
        .map(|path| metadata::read(path, include_cover))
        .unwrap_or_default();
    if let Some(codec) = record["codec"].as_str().filter(|codec| !codec.is_empty()) {
        info.codec = Some(codec.to_owned());
    }
    if let Some(bitrate) = record["bitrateKbps"]
        .as_u64()
        .and_then(|value| u32::try_from(value).ok())
        .filter(|value| *value > 0)
    {
        info.bitrate = Some(bitrate);
    }
    let cover = if include_cover {
        path.zip(info.cover.take())
            .and_then(|(path, bytes)| cover_url(path, &bytes))
            .or_else(|| record["coverUrl"].as_str().map(str::to_owned))
    } else {
        None
    };
    (info, cover)
}

fn cover_url(path: &Path, bytes: &[u8]) -> Option<String> {
    let extension = if bytes.starts_with(b"\x89PNG") {
        "png"
    } else if bytes.starts_with(b"\xff\xd8") {
        "jpg"
    } else if bytes.starts_with(b"GIF8") {
        "gif"
    } else if bytes.starts_with(b"BM") {
        "bmp"
    } else if bytes.starts_with(b"RIFF") && bytes.get(8..12) == Some(b"WEBP") {
        "webp"
    } else {
        return None;
    };
    let resolved = fs::canonicalize(path).ok()?;
    let info = fs::metadata(&resolved).ok()?;
    let mut key = DefaultHasher::new();
    resolved.hash(&mut key);
    info.modified().ok().hash(&mut key);
    info.len().hash(&mut key);
    let dir = config::cover_dir();
    let cover = dir.join(format!("{:016x}.{extension}", key.finish()));
    if !cover.is_file() {
        fs::create_dir_all(&dir).ok()?;
        #[cfg(target_os = "android")]
        if !cover_room(&dir, bytes.len() as u64) {
            return None;
        }
        let mut temp = tempfile::NamedTempFile::new_in(dir).ok()?;
        temp.write_all(bytes).ok()?;
        temp.persist(&cover).ok()?;
    }
    Url::from_file_path(cover).ok().map(Into::into)
}

#[cfg(target_os = "android")]
fn cover_room(dir: &Path, bytes: u64) -> bool {
    use std::os::unix::ffi::OsStrExt;

    let Ok(path) = std::ffi::CString::new(dir.as_os_str().as_bytes()) else {
        return false;
    };
    let mut stats = std::mem::MaybeUninit::<libc::statvfs>::uninit();
    // The struct is initialized when statvfs succeeds.
    if unsafe { libc::statvfs(path.as_ptr(), stats.as_mut_ptr()) } != 0 {
        return false;
    }
    let stats = unsafe { stats.assume_init() };
    stats.f_bavail.saturating_mul(stats.f_frsize) >= (1 << 30) + bytes
}

// Device music, before the user has said whether they want it: the question
// the front asks when the Wave or Device music is opened (Playlist.offer).
// Either answer is kept, and the setting stays in the source's settings.
fn device_offer(tr: &impl Fn(&str) -> String) -> Value {
    json!({
        "question": tr("Show all the music on this device, or only what you keep in CloudMus?"),
        "accept": {"label": tr("All of it"), "values": {"deviceMusic": true}},
        "decline": {"label": tr("Only mine"), "values": {"deviceMusic": false}}
    })
}

pub fn playlists(tr: impl Fn(&str) -> String) -> Value {
    let library = Library::new(&tr);
    let undecided = config::host_library().is_some() && config::device_music_choice().is_none();
    // The wave first, when there's music to make it of, or may be.
    let wave = (undecided || !library.playlists.is_empty()).then(|| {
        let mut wave = crate::wave::playlist(&tr);
        if undecided {
            wave["offer"] = device_offer(&tr);
        }
        wave
    });
    // Then Device music, there to be asked for.
    let device = (undecided && !library.playlists.contains_key(HOST_DEVICE_ID)).then(|| {
        json!({
            "id": HOST_DEVICE_ID, "title": tr("Device music"), "trackCount": 0, "kind": "playlist",
            "featured": true, "coverIcon": "device", "offer": device_offer(&tr)
        })
    });
    // A folder with folders inside is shown as one; with only tracks, as an
    // album (Playlist.coverIcon), unless its group names its own.
    let parents: HashSet<&str> = library
        .playlists
        .values()
        .filter_map(|list| list.parent.as_deref())
        .collect();
    let lists: Vec<_> = wave
        .into_iter()
        .chain(device)
        .chain(library.lists().map(|(id, list)| {
            let mut playlist = json!({
                "id": id, "title": list.title, "trackCount": list.tracks.len(), "kind": "playlist"
            });
            if let Some(parent) = &list.parent {
                playlist["parentId"] = json!(parent);
            }
            let icon = list
                .icon
                .unwrap_or(if parents.contains(id) { "folder" } else { "album" });
            playlist["coverIcon"] = json!(icon);
            if list.deletable {
                playlist["deletable"] = json!(true);
            }
            // Where it was while it asked (device_offer), at the top.
            if id == HOST_DEVICE_ID {
                playlist["featured"] = json!(true);
            }
            let size: u64 = list.tracks.iter().map(Track::size).sum();
            if size > 0 {
                playlist["sizeBytes"] = json!(size);
            }
            playlist
        }))
        .collect();
    json!({"playlists": lists})
}

// The parent playlists repeat their children's tracks.
fn unique_tracks(library: &Library) -> impl Iterator<Item = &Track> {
    let mut seen = HashSet::new();
    library.lists().flat_map(|(_, list)| &list.tracks)
        .filter(move |track| seen.insert(track.id()))
}

pub(crate) fn pool(tr: impl Fn(&str) -> String) -> Vec<Track> {
    unique_tracks(&Library::new(tr)).cloned().collect()
}

struct Album<'a> {
    tracks: Vec<(&'a Track, &'a metadata::Metadata)>,
}

impl<'a> Album<'a> {
    fn year(&self) -> Option<u32> {
        self.tracks.iter().find_map(|(_, info)| info.year)
    }

    fn artists(&self) -> Vec<&String> {
        let mut names = HashSet::new();
        self.tracks.iter()
            .flat_map(|(_, info)| {
                if info.album_artist.is_empty() {
                    info.artists.as_slice()
                } else {
                    std::slice::from_ref(&info.album_artist)
                }
            })
            .filter(|name| names.insert(*name))
            .collect()
    }

    fn playlist(&self, id: &str, cover: &Value) -> Value {
        let (_, first) = self.tracks[0];
        let artists: Vec<_> = self.artists()
            .into_iter()
            .map(|name| json!({"id": name, "name": name}))
            .collect();
        let mut playlist = json!({
            "id": id, "kind": "album", "coverIcon": "album",
            "title": first.album, "trackCount": self.tracks.len(), "artists": artists
        });
        if let Some(year) = self.year() {
            playlist["year"] = json!(year);
        }
        if let Some(url) = cover.as_str() {
            playlist["coverUrl"] = json!(url);
        }
        playlist
    }
}

fn browse_tracks(library: &Library) -> Vec<(&Track, metadata::Metadata)> {
    unique_tracks(library)
        .filter_map(|track| Some((track, track.browse_tags()?)))
        .collect()
}

fn albums<'a>(tracks: &'a [(&Track, metadata::Metadata)]) -> BTreeMap<String, Album<'a>> {
    let mut albums = BTreeMap::new();
    for (track, info) in tracks {
        if let Some(id) = track.album_id(info) {
            albums.entry(id)
                .or_insert_with(|| Album { tracks: Vec::new() })
                .tracks.push((*track, info));
        }
    }
    for album in albums.values_mut() {
        album.tracks.sort_by_key(|(track, info)| {
            let file = track.path().unwrap_or_else(|| Path::new(track.id()));
            (info.disc.unwrap_or(1), info.track.unwrap_or(u32::MAX), file.file_name(), track.id())
        });
    }
    albums
}

fn credited(info: &metadata::Metadata, name: &str) -> bool {
    info.artists.iter().any(|artist| artist == name)
}

fn popular(name: &str, count: usize) -> Value {
    json!({
        "id": format!("{ARTIST_PREFIX}{name}"), "title": name,
        "trackCount": count, "kind": "artistTracks"
    })
}

pub fn artist(name: &str, tr: impl Fn(&str) -> String) -> Option<Value> {
    if !known_tag(name) {
        return None;
    }
    let library = Library::new(&tr);
    let tagged = browse_tracks(&library);
    let count = tagged.iter().filter(|(_, info)| credited(info, name)).count();
    let albums = albums(&tagged);
    let mut releases: Vec<_> = albums.iter()
        .filter(|(_, album)| album.tracks.iter()
            .any(|(_, info)| credited(info, name) || info.album_artist == name))
        .collect();
    if count == 0 && releases.is_empty() {
        return None;
    }
    releases.sort_by_key(|(_, album)| std::cmp::Reverse(album.year()));
    let releases: Vec<_> = releases.into_iter()
        .map(|(id, album)| album.playlist(id, &album.tracks[0].0.track()["coverUrl"]))
        .collect();
    Some(json!({
        "id": name, "name": name, "albums": releases,
        "links": [], "similar": [], "popular": popular(name, count)
    }))
}

pub fn tracks(id: &str, tr: impl Fn(&str) -> String) -> Option<Value> {
    let library = Library::new(&tr);
    if let Some(playlist) = library.playlists.get(id) {
        return Some(json!({"tracks": playlist.tracks.iter().map(Track::track).collect::<Vec<_>>() }));
    }
    let tagged = browse_tracks(&library);
    if let Some(name) = id.strip_prefix(ARTIST_PREFIX).filter(|name| known_tag(name)) {
        let tracks: Vec<_> = tagged.iter()
            .filter(|(_, info)| credited(info, name))
            .map(|(track, _)| track.track())
            .collect();
        if !tracks.is_empty() || tagged.iter().any(|(_, info)| info.album_artist == name && !info.album.is_empty()) {
            return Some(json!({"playlist": popular(name, tracks.len()), "tracks": tracks}));
        }
    }
    let albums = albums(&tagged);
    let (album_id, album) = albums.get_key_value(id).or_else(|| {
        // History from before album browsing used the title as its id.
        albums.iter().find(|(_, album)| album.tracks[0].1.album == id)
    })?;
    let tracks: Vec<_> = album.tracks.iter().map(|(track, _)| track.track()).collect();
    Some(json!({"playlist": album.playlist(album_id, &tracks[0]["coverUrl"]), "tracks": tracks}))
}

const SEARCH_TRACK_LIMIT: usize = 100;
const SEARCH_ALBUM_LIMIT: usize = 30;
const SEARCH_ARTIST_LIMIT: usize = 30;

fn fold(text: &str) -> String {
    text.to_lowercase().replace('ё', "е")
}

fn matches_words(words: &[String], text: &str) -> bool {
    let folded = fold(text);
    words.iter().all(|word| folded.contains(word))
}

fn rank(title: &str, query: &str) -> u8 {
    let title = fold(title);
    if title == query {
        0
    } else if title.starts_with(query) {
        1
    } else {
        2
    }
}

fn search_words(query: &str) -> Vec<String> {
    query
        .split_whitespace()
        .map(fold)
        .filter(|word| !word.is_empty())
        .collect()
}

// The best `limit` of them: tracks and covers are read from the files only then.
fn take_ranked<T>(mut hits: Vec<(u8, String, String, T)>, limit: usize) -> Vec<T> {
    hits.sort_by(|a, b| a.0.cmp(&b.0).then(a.1.cmp(&b.1)).then(a.2.cmp(&b.2)));
    hits.truncate(limit);
    hits.into_iter().map(|(_, _, _, value)| value).collect()
}

pub fn search(query: &str, tr: impl Fn(&str) -> String) -> Value {
    let words = search_words(query);
    if words.is_empty() {
        return json!({"artists": [], "albums": [], "tracks": []});
    }
    let folded_query = words.join(" ");
    let library = Library::new(&tr);
    let tagged = browse_tracks(&library);

    let mut track_hits: Vec<(u8, String, String, &Track)> = Vec::new();
    for (track, info) in &tagged {
        let title = title_or_file_name(track, &info.title);
        let mut hay = String::new();
        hay.push_str(&title);
        for artist in &info.artists {
            hay.push(' ');
            hay.push_str(artist);
        }
        if !info.album.is_empty() {
            hay.push(' ');
            hay.push_str(&info.album);
        }
        if matches_words(&words, &hay) {
            let rank_key = rank(&title, &folded_query);
            let sort_title = fold(&title);
            track_hits.push((rank_key, sort_title, track.id().to_owned(), *track));
        }
    }
    let tracks: Vec<_> = take_ranked(track_hits, SEARCH_TRACK_LIMIT)
        .into_iter()
        .map(Track::track)
        .collect();

    let album_map = albums(&tagged);
    let mut album_hits: Vec<(u8, String, String, (&String, &Album))> = Vec::new();
    for (id, album) in &album_map {
        let (_, first) = album.tracks[0];
        let artists = album.artists();
        let mut hay = first.album.clone();
        for artist in &artists {
            hay.push(' ');
            hay.push_str(artist);
        }
        if matches_words(&words, &hay) {
            let rank_key = rank(&first.album, &folded_query);
            let sort_title = fold(&first.album);
            album_hits.push((rank_key, sort_title, id.clone(), (id, album)));
        }
    }
    let album_values: Vec<_> = take_ranked(album_hits, SEARCH_ALBUM_LIMIT)
        .into_iter()
        .map(|(id, album)| album.playlist(id, &album.tracks[0].0.track()["coverUrl"]))
        .collect();

    let mut names = BTreeSet::new();
    for (_, info) in &tagged {
        for artist in &info.artists {
            if known_tag(artist) {
                names.insert(artist.as_str());
            }
        }
        if known_tag(&info.album_artist) {
            names.insert(info.album_artist.as_str());
        }
    }
    let mut artist_hits: Vec<(u8, String, String, Value)> = Vec::new();
    for name in names {
        if matches_words(&words, name) {
            let rank_key = rank(name, &folded_query);
            let sort_title = fold(name);
            artist_hits.push((rank_key, sort_title, name.to_owned(), json!({"id": name, "name": name})));
        }
    }
    let artist_values: Vec<_> = take_ranked(artist_hits, SEARCH_ARTIST_LIMIT);

    json!({"artists": artist_values, "albums": album_values, "tracks": tracks})
}

// Deletes the tracks it can (files), hands back the ones the front's media
// library keeps (docs/protocol.md §7.11), and says why for the rest. A folder
// a deleted file leaves empty goes too, up to the folder it was found under.
fn delete(library: &Library, ids: &[&str], tr: &impl Fn(&str) -> String) -> Value {
    let mut tracks = std::collections::HashMap::new();
    for (_, list) in library.lists() {
        for track in &list.tracks {
            tracks.entry(track.id()).or_insert(track);
        }
    }
    let (mut deleted, mut host, mut failed) = (Vec::new(), Vec::new(), Vec::new());
    for &id in ids {
        match tracks.get(id) {
            None => failed.push(json!({"trackId": id, "message": tr("Track not found")})),
            Some(Track::Media(record)) => match record["uri"].as_str() {
                Some(uri) => host.push(json!({"trackId": id, "uri": uri})),
                None => failed.push(json!({"trackId": id, "message": tr("Track not found")})),
            },
            Some(Track::File { path, root, .. }) => match fs::remove_file(path) {
                Ok(()) => {
                    deleted.push(json!(id));
                    let mut folder = path.parent();
                    while let Some(dir) = folder.filter(|dir| dir.starts_with(root) && *dir != root.as_path()) {
                        // Only an empty one: fails otherwise, and that's the end.
                        if fs::remove_dir(dir).is_err() {
                            break;
                        }
                        folder = dir.parent();
                    }
                }
                Err(error) => {
                    eprintln!("local-folder: delete {}: {error}", path.display());
                    failed.push(json!({"trackId": id, "message": format!("{}: {error}", path.display())}));
                }
            },
        }
    }
    json!({"deleted": deleted, "host": host, "failed": failed})
}

pub fn delete_tracks(ids: &[&str], tr: impl Fn(&str) -> String) -> Value {
    delete(&Library::new(&tr), ids, &tr)
}

/// None if there's no such playlist, or it isn't one to delete.
pub fn delete_playlist(id: &str, tr: impl Fn(&str) -> String) -> Option<Value> {
    let library = Library::new(&tr);
    let (_, list) = library.lists().find(|(key, list)| *key == id && list.deletable)?;
    let ids: Vec<&str> = list.tracks.iter().map(Track::id).collect();
    Some(delete(&library, &ids, &tr))
}

fn resolve_file(root: &Path, id: &str) -> Option<Value> {
    let path = Path::new(id);
    if !path
        .components()
        .all(|part| matches!(part, Component::Normal(_)))
    {
        return None;
    }
    let root = fs::canonicalize(root).ok()?;
    let resolved = fs::canonicalize(root.join(path)).ok()?;
    if !resolved.starts_with(root) || !resolved.is_file() {
        return None;
    }
    let url = Url::from_file_path(&resolved).ok()?;
    let info = metadata::read(&resolved, false);
    let mime =
        metadata::mime(&metadata::extension(&resolved)).unwrap_or("application/octet-stream");
    let mut stream = json!({"kind": "url", "url": url.as_str(), "mimeType": mime});
    if let Some(codec) = info.codec {
        stream["codec"] = json!(codec);
    }
    if let Some(bitrate) = info.bitrate {
        stream["bitrateKbps"] = json!(bitrate);
    }
    Some(stream)
}

pub fn resolve(id: &str) -> Option<Value> {
    if let (Some(index), Some(suffix)) = (config::host_library(), id.strip_prefix("@android/")) {
        let data: Value = serde_json::from_slice(&fs::read(index).ok()?).ok()?;
        let (kind, path) = suffix.split_once('/')?;
        if kind == "media" {
            let record = data["items"]
                .as_array()?
                .iter()
                .find(|item| item["id"] == id)?;
            let uri = record["uri"].as_str()?.strip_prefix("content://media/")?;
            let mime = record["mimeType"]
                .as_str()
                .filter(|value| !value.is_empty())
                .unwrap_or("application/octet-stream");
            let (info, _) = media_metadata(record, false);
            let mut stream =
                json!({"kind": "url", "url": format!("content://media/{uri}"), "mimeType": mime});
            if let Some(codec) = info.codec {
                stream["codec"] = json!(codec);
            }
            if let Some(bitrate) = info.bitrate {
                stream["bitrateKbps"] = json!(bitrate);
            }
            return Some(stream);
        }
        let root = data["folders"]
            .as_array()?
            .iter()
            .find(|root| root["id"] == kind)?["path"]
            .as_str()?;
        return resolve_file(Path::new(root), path);
    }
    resolve_file(&config::music_root()?, id)
}
