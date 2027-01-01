use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::ffi::OsString;
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, LazyLock, Mutex, RwLock};
use std::time::{Duration, Instant, SystemTime};

use serde_json::{json, Value};
use url::Url;

use crate::{config, metadata};

const ROOT: &str = "__root__";
const VOLUME_PREFIX: &str = "@volume/";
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
    // Where it's listed among the others: its group, volume, then its path.
    order: (u8, String, String),
    // Its tracks can be deleted with it (catalog.deletePlaylist).
    deletable: bool,
    // A glyph for its generated cover (Playlist.coverIcon).
    icon: Option<&'static str>,
    tracks: Vec<Track>,
}

#[derive(Clone)]
pub(crate) enum Track {
    // The root is the folder deleting a file never empties away.
    File {
        id: String,
        file: AudioFile,
        root: PathBuf,
        mount: Option<Arc<Mount>>,
    },
    Media(Value, Option<Arc<Mount>>),
}

#[derive(Clone)]
pub(crate) struct AudioFile {
    path: PathBuf,
    canonical: PathBuf,
    size: u64,
}

#[derive(Clone)]
struct Volume {
    id: String,
    title: String,
    mount: Arc<Mount>,
}

pub(crate) struct Mount {
    path: PathBuf,
    canonical: PathBuf,
    token: String,
    serial: u64,
    mounted: AtomicBool,
    writable: AtomicBool,
    scan: Mutex<ScanCache>,
}

#[derive(Default)]
struct ScanCache {
    generation: u64,
    files: Option<Arc<Vec<AudioFile>>>,
}

#[derive(Default)]
struct Volumes {
    active: BTreeMap<String, Volume>,
    // EJECT can arrive while the path is still readable by musicDir or MediaStore.
    detached: HashMap<PathBuf, Arc<Mount>>,
    serial: u64,
}

static VOLUMES: LazyLock<RwLock<Volumes>> = LazyLock::new(RwLock::default);

impl Volume {
    fn files(&self, refresh: bool) -> Arc<Vec<AudioFile>> {
        let mount = &self.mount;
        if !mount.is_mounted() {
            return Arc::default();
        }
        let generation = {
            let mut cache = mount.scan.lock().unwrap();
            if let Some(files) = cache.files.as_ref().filter(|_| !refresh) {
                return Arc::clone(files);
            }
            cache.generation += 1;
            cache.generation
        };
        let start = Instant::now();
        let files = scan(&mount.path, || mount.is_mounted(), &[], None);
        eprintln!(
            "local-folder: volume {:?}: {} tracks in {:.1} ms",
            self.id,
            files.len(),
            start.elapsed().as_secs_f64() * 1000.0
        );
        let mut cache = mount.scan.lock().unwrap();
        if !mount.is_mounted() {
            return Arc::default();
        }
        let files = Arc::new(files);
        if cache.generation == generation {
            cache.files = Some(Arc::clone(&files));
        }
        files
    }
}

impl Mount {
    fn is_mounted(&self) -> bool {
        self.mounted.load(Ordering::Acquire)
    }

    fn can_delete(&self) -> bool {
        self.is_mounted() && self.writable.load(Ordering::Acquire)
    }

    fn invalidate(&self) {
        let mut cache = self.scan.lock().unwrap();
        cache.generation += 1;
        cache.files = None;
    }
}

// Escape the delimiter and the escape character so ids remain distinct.
fn volume_id(id: &str) -> String {
    id.replace('%', "%25").replace('/', "%2F")
}

fn read_host(index: &Path) -> Option<Value> {
    let bytes = fs::read(index).ok()?;
    serde_json::from_slice(&bytes)
        .map_err(|error| eprintln!("local-folder: read the host's media library: {error}"))
        .ok()
}

pub fn set_host_library(index: PathBuf) {
    let data = read_host(&index);
    let (mut previous, mut serial) = {
        let volumes = VOLUMES.read().unwrap();
        (volumes.active.clone(), volumes.serial)
    };
    let mut active = BTreeMap::new();
    for entry in data
        .as_ref()
        .and_then(|data| data["volumes"].as_array())
        .into_iter()
        .flatten()
    {
        let (Some(id), Some(title), Some(path), Some(token)) = (
            entry["id"].as_str(),
            entry["title"].as_str(),
            entry["path"].as_str(),
            entry["mount"].as_str(),
        ) else {
            continue;
        };
        let path = PathBuf::from(path);
        if !path.is_absolute() {
            continue;
        }
        let id_segment = volume_id(id);
        let writable = entry["writable"] == true;
        let same_mount = previous
            .get(&id_segment)
            .is_some_and(|volume| volume.mount.path == path && volume.mount.token == token);
        let mount = if same_mount {
            previous.remove(&id_segment).expect("matching mount").mount
        } else {
            serial += 1;
            Arc::new(Mount {
                canonical: fs::canonicalize(&path).unwrap_or_else(|_| path.clone()),
                path,
                token: token.to_owned(),
                serial,
                mounted: AtomicBool::new(true),
                writable: AtomicBool::new(writable),
                scan: Mutex::default(),
            })
        };
        mount.writable.store(writable, Ordering::Release);
        active.insert(
            id_segment,
            Volume {
                id: id.to_owned(),
                title: title.to_owned(),
                mount,
            },
        );
    }
    let mut volumes = VOLUMES.write().unwrap();
    volumes.active = active;
    volumes.serial = serial;
    for volume in previous.into_values() {
        volume.mount.mounted.store(false, Ordering::Release);
        volume.mount.invalidate();
        volumes
            .detached
            .insert(volume.mount.path.clone(), volume.mount);
    }
    let Volumes {
        active, detached, ..
    } = &mut *volumes;
    detached.retain(|_, old| {
        !active
            .values()
            .any(|volume| volume.mount.path == old.path || volume.mount.canonical == old.canonical)
    });
    config::set_host_library(index);
}

struct Library {
    playlists: BTreeMap<String, Playlist>,
    seen: HashSet<PathBuf>,
}

// The groups of the top level, in the order they're listed.
const MUSIC_FOLDER: u8 = 0;
const REMOVABLE: u8 = 1;
const SAVED: u8 = 2;
const DEVICE: u8 = 3;
// The host's music besides the app's own (add_host).
const HOST_DEVICE_ID: &str = "@android/device-media";
const SHARED_MUSIC: &str = "Music/CloudMus/";

fn mount_at<'a>(
    path: &Path,
    mounts: impl Iterator<Item = &'a Arc<Mount>>,
) -> Option<&'a Arc<Mount>> {
    mounts
        .filter(|mount| path.starts_with(&mount.canonical) || path.starts_with(&mount.path))
        .max_by_key(|mount| mount.canonical.as_os_str().len())
}

type VolumeTree = (Arc<Mount>, Arc<Vec<AudioFile>>);

fn relative_id(path: &Path) -> Option<String> {
    path.components()
        .map(|part| match part {
            Component::Normal(text) => text.to_str(),
            _ => None,
        })
        .collect::<Option<Vec<_>>>()
        .map(|parts| parts.join("/"))
}

type Entries = Arc<Vec<(OsString, bool)>>;

#[derive(PartialEq, Eq)]
struct DirectoryStamp {
    modified: SystemTime,
    #[cfg(unix)]
    identity: (u64, u64, i64, i64),
    #[cfg(windows)]
    created: Option<SystemTime>,
}

impl DirectoryStamp {
    fn read(path: &Path) -> Option<Self> {
        let stat = path.metadata().ok()?;
        let modified = stat.modified().ok()?;
        // A later change can still get this same timestamp on a coarse clock.
        if modified.elapsed().ok()? < Duration::from_secs(2) {
            return None;
        }
        #[cfg(unix)]
        use std::os::unix::fs::MetadataExt;
        Some(Self {
            modified,
            // The path could now name a different directory with the same mtime.
            #[cfg(unix)]
            identity: (stat.dev(), stat.ino(), stat.ctime(), stat.ctime_nsec()),
            #[cfg(windows)]
            created: stat.created().ok(),
        })
    }
}

type FolderEntries = HashMap<PathBuf, (DirectoryStamp, Entries)>;

#[derive(Default)]
struct FolderCache {
    started: u64,
    published: u64,
    entries: Arc<FolderEntries>,
}

static FOLDERS: LazyLock<Mutex<FolderCache>> = LazyLock::new(Mutex::default);

struct FolderScan<'a> {
    cache: &'a Mutex<FolderCache>,
    generation: u64,
    previous: Arc<FolderEntries>,
    visited: FolderEntries,
    indexed_root: Option<PathBuf>,
}

impl<'a> FolderScan<'a> {
    fn new(cache: &'a Mutex<FolderCache>) -> Self {
        let mut state = cache.lock().unwrap();
        state.started += 1;
        Self {
            cache,
            generation: state.started,
            previous: Arc::clone(&state.entries),
            visited: HashMap::new(),
            indexed_root: None,
        }
    }

    fn entries(&mut self, path: &Path, resolved: &Path, active: &impl Fn() -> bool) -> Entries {
        let stamp = DirectoryStamp::read(resolved);
        let (entries, complete) = match self.previous.get(resolved) {
            Some((previous, entries)) if stamp.as_ref() == Some(previous) => {
                (Arc::clone(entries), true)
            }
            _ => read_entries(path, active),
        };
        if let Some(stamp) = stamp.filter(|_| complete) {
            self.visited
                .insert(resolved.to_owned(), (stamp, Arc::clone(&entries)));
        }
        entries
    }

    fn finish(self) {
        let mut state = self.cache.lock().unwrap();
        if self.generation > state.published {
            // Replace the snapshot so vanished directories and unused roots are dropped.
            state.entries = Arc::new(self.visited);
            state.published = self.generation;
        }
    }
}

#[cfg(test)]
thread_local! {
    static DIRECTORY_READS: std::cell::Cell<usize> = const { std::cell::Cell::new(0) };
}

fn read_entries(path: &Path, active: &impl Fn() -> bool) -> (Entries, bool) {
    #[cfg(test)]
    DIRECTORY_READS.with(|reads| reads.set(reads.get() + 1));
    match fs::read_dir(path) {
        Ok(entries) => {
            let mut complete = true;
            let mut names = Vec::new();
            for entry in entries.take_while(|_| active()) {
                match entry {
                    Ok(entry) => {
                        // A link to a folder isn't followed: it could lead out, or round.
                        let directory = entry.file_type().map(|kind| kind.is_dir());
                        complete &= directory.is_ok();
                        names.push((entry.file_name(), directory.unwrap_or(false)));
                    }
                    Err(_) => complete = false,
                }
            }
            names.sort_unstable();
            (Arc::new(names), complete)
        }
        Err(error) => {
            if active() && error.kind() != std::io::ErrorKind::NotFound {
                eprintln!("local-folder: read_dir {}: {error}", path.display());
            }
            (Arc::default(), false)
        }
    }
}

// Scan once for a removable volume. An overlapping configured or managed
// folder uses those same entries, with paths and ids relative to its own root.
fn scan(
    root: &Path,
    active: impl Fn() -> bool,
    trees: &[VolumeTree],
    mut folders: Option<&mut FolderScan>,
) -> Vec<AudioFile> {
    let tree_at = |path: &Path| {
        mount_at(path, trees.iter().map(|(mount, _)| mount))
            .and_then(|found| trees.iter().find(|(mount, _)| Arc::ptr_eq(mount, found)))
    };
    if !active() || tree_at(root).is_some_and(|(mount, _)| !mount.is_mounted()) {
        return Vec::new();
    }
    let Ok(canonical) = fs::canonicalize(root) else {
        return Vec::new();
    };
    let mut found = Vec::new();
    let mut directories = vec![root.to_path_buf()];
    while let Some(directory) = directories.pop() {
        if !active() {
            break;
        }
        let Ok(resolved) = fs::canonicalize(&directory) else {
            continue;
        };
        if !resolved.starts_with(&canonical) {
            continue;
        }
        if let Some((mount, files)) = tree_at(&resolved) {
            if let Ok(relative) = resolved.strip_prefix(&mount.canonical) {
                let base = mount.path.join(relative);
                found.extend(
                    files
                        .iter()
                        .take_while(|_| mount.is_mounted())
                        .filter_map(|file| {
                            let suffix = file.path.strip_prefix(&base).ok()?;
                            file.canonical.starts_with(&canonical).then(|| AudioFile {
                                path: directory.join(suffix),
                                ..file.clone()
                            })
                        }),
                );
            }
            continue;
        }
        if folders
            .as_ref()
            .and_then(|scan| scan.indexed_root.as_ref())
            .is_some_and(|root| resolved.starts_with(root))
        {
            continue;
        }
        let entries = match folders
            .as_deref_mut()
            .filter(|_| tree_at(&directory).is_none())
        {
            Some(folders) => folders.entries(&directory, &resolved, &active),
            None => read_entries(&directory, &active).0,
        };
        for (name, is_directory) in entries.iter() {
            if !active() {
                break;
            }
            if *is_directory {
                if name.to_str().is_some() {
                    directories.push(directory.join(name));
                }
            } else if let Some(file) = audio_file(directory.join(name), &canonical, trees) {
                found.push(file);
            }
        }
    }
    found
}

fn audio_file(path: PathBuf, root: &Path, trees: &[VolumeTree]) -> Option<AudioFile> {
    metadata::mime(&metadata::extension(&path))?;
    let canonical = fs::canonicalize(&path).ok()?;
    if !canonical.starts_with(root)
        || mount_at(&canonical, trees.iter().map(|(mount, _)| mount))
            .is_some_and(|mount| !mount.is_mounted())
    {
        return None;
    }
    let size = fs::metadata(&canonical)
        .ok()
        .filter(fs::Metadata::is_file)?
        .len();
    Some(AudioFile {
        path,
        canonical,
        size,
    })
}

fn host_indexes_folder(root: &Path, data: &Value) -> bool {
    data["scope"] == "all"
        && data["items"].as_array().is_some_and(|items| {
            items.iter().any(|item| {
                let relative = item["relativePath"]
                    .as_str()
                    .and_then(|path| path.strip_prefix(SHARED_MUSIC));
                // The suffix must match exactly, so neither an ancestor nor
                // a subfolder of the save folder can stand in for it.
                item["own"] == true
                    && media_path(item)
                        .and_then(Path::parent)
                        .and_then(|parent| parent.strip_prefix(root).ok())
                        .zip(relative)
                        .is_some_and(|(suffix, relative)| suffix == Path::new(relative))
            })
        })
}

impl Library {
    fn new(tr: impl Fn(&str) -> String, refresh: bool) -> Self {
        let mut library = Self {
            playlists: BTreeMap::new(),
            seen: HashSet::new(),
        };
        let mut folders = FolderScan::new(&FOLDERS);
        let (volumes, detached, index) = {
            let volumes = VOLUMES.read().unwrap();
            (
                volumes.active.clone(),
                volumes.detached.clone(),
                config::host_library(),
            )
        };
        let host = index.as_deref().and_then(read_host);
        let device_music = host.is_some() && config::device_music();
        let trees: Vec<VolumeTree> = volumes
            .values()
            .map(|volume| (Arc::clone(&volume.mount), volume.files(refresh)))
            .chain(detached.into_values().map(|mount| (mount, Arc::default())))
            .collect();
        let music_root = config::music_root();
        let indexed_root = music_root.as_ref().filter(|root| {
            device_music
                && host
                    .as_ref()
                    .is_some_and(|data| host_indexes_folder(root, data))
        });
        folders.indexed_root = indexed_root.and_then(|root| fs::canonicalize(root).ok());
        if let Some(root) = music_root.as_ref().filter(|_| indexed_root.is_none()) {
            let tracks = library.scan_folder(root, "", index.is_some(), &trees, &mut folders);
            // With the device's own library beside it, it's one folder among
            // others: named as such.
            let title = match (&host, root.file_name().and_then(|name| name.to_str())) {
                (Some(_), Some(name)) => name.to_owned(),
                _ => tr("All music"),
            };
            library.add_tree(MUSIC_FOLDER, ROOT, title, "", (false, false), None, tracks);
        }
        for ((segment, volume), (mount, files)) in volumes.iter().zip(&trees) {
            if !mount.is_mounted() {
                continue;
            }
            let root_id = format!("{VOLUME_PREFIX}{segment}");
            let prefix = format!("{root_id}/");
            let tracks = files
                .iter()
                .take_while(|_| mount.is_mounted())
                .filter_map(|file| {
                    let track = file_track(file.clone(), &mount.path, &prefix, Some(mount))?;
                    library.seen.insert(file.canonical.clone());
                    Some(track)
                })
                .collect();
            library.add_tree(
                REMOVABLE,
                &root_id,
                volume.title.clone(),
                &prefix,
                (true, false),
                Some("removable"),
                tracks,
            );
        }
        if let Some(data) = host {
            library.add_host(&data, &trees, &mut folders, device_music, tr);
        }
        folders.finish();
        library
    }

    fn scan_folder(
        &mut self,
        root: &Path,
        prefix: &str,
        deduplicate: bool,
        trees: &[VolumeTree],
        folders: &mut FolderScan,
    ) -> Vec<(Vec<String>, Track)> {
        scan(root, || true, trees, Some(folders))
            .into_iter()
            .filter_map(|file| {
                let mount = mount_at(&file.canonical, trees.iter().map(|(mount, _)| mount));
                if mount.is_some_and(|mount| !mount.is_mounted()) {
                    return None;
                }
                let canonical = file.canonical.clone();
                let track = file_track(file, root, prefix, mount)?;
                if deduplicate && !self.seen.insert(canonical) {
                    return None;
                }
                Some(track)
            })
            .collect()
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
        (nested, delete_root): (bool, bool),
        icon: Option<&'static str>,
        tracks: Vec<(Vec<String>, Track)>,
    ) {
        if tracks.is_empty() {
            return;
        }
        let volume = if group == REMOVABLE { root_id } else { "" };
        let mut lists: BTreeMap<String, Playlist> = BTreeMap::new();
        for (folders, track) in tracks {
            for depth in 1..=folders.len() {
                let path = folders[..depth].join("/");
                let parent = if depth > 1 {
                    Some(playlist_folder_id(format!("{folder_prefix}{}", folders[..depth - 1].join("/"))))
                } else {
                    nested.then(|| root_id.to_owned())
                };
                let list = lists
                    .entry(playlist_folder_id(format!("{folder_prefix}{path}")))
                    .or_insert_with(|| Playlist {
                        title: folders[depth - 1].clone(),
                        parent,
                        order: (group, volume.to_owned(), path),
                        deletable: true,
                        icon: None,
                        tracks: Vec::new(),
                    });
                list.deletable &= track.deletable();
                list.tracks.push(track.clone());
            }
            let list = lists.entry(root_id.to_owned()).or_insert_with(|| Playlist {
                title: root_title.clone(),
                parent: None,
                order: (group, volume.to_owned(), String::new()),
                // The device's own groups can be emptied as a whole; the
                // music folder's root is the user's own folder, left alone.
                deletable: delete_root,
                icon,
                tracks: Vec::new(),
            });
            list.deletable &= track.deletable();
            list.tracks.push(track);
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
    fn add_host(
        &mut self,
        data: &Value,
        trees: &[VolumeTree],
        folders: &mut FolderScan,
        device_music: bool,
        tr: impl Fn(&str) -> String,
    ) {
        const SAVED_ID: &str = "@android/saved-media";
        const DEVICE_ID: &str = HOST_DEVICE_ID;
        let mut saved = Vec::new();
        if let Some(roots) = data["folders"].as_array() {
            for root in roots {
                let (Some(id), Some(path)) = (root["id"].as_str(), root["path"].as_str()) else {
                    continue;
                };
                saved.extend(self.scan_folder(
                    Path::new(path),
                    &format!("@android/{id}/"),
                    true,
                    trees,
                    folders,
                ));
            }
        }
        let mut device = Vec::new();
        if let Some(records) = data["items"].as_array() {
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
                let path = media_path(record);
                let mounts = || trees.iter().map(|(mount, _)| mount);
                let mut mount = path.and_then(|path| mount_at(path, mounts()));
                if mount.is_some_and(|mount| !mount.is_mounted()) {
                    continue;
                }
                if let Some(canonical) = path.and_then(|path| fs::canonicalize(path).ok()) {
                    if self.seen.contains(&canonical) {
                        continue;
                    }
                    mount = mount_at(&canonical, mounts()).or(mount);
                    if mount.is_some_and(|mount| !mount.is_mounted()) {
                        continue;
                    }
                }
                let relative = record["relativePath"].as_str().unwrap_or_default();
                let relative = if own {
                    relative.strip_prefix(SHARED_MUSIC).unwrap_or_default()
                } else {
                    relative
                };
                let folders = relative
                    .split('/')
                    .filter(|part| !part.is_empty())
                    .map(str::to_owned)
                    .collect();
                let entry = (folders, Track::Media(record.clone(), mount.cloned()));
                if own {
                    saved.push(entry);
                } else {
                    device.push(entry);
                }
            }
        }
        self.add_tree(
            SAVED,
            SAVED_ID,
            tr("Saved tracks"),
            &format!("{SAVED_ID}/"),
            (true, true),
            Some("saved"),
            saved,
        );
        self.add_tree(
            DEVICE,
            DEVICE_ID,
            tr("Device music"),
            &format!("{DEVICE_ID}/"),
            (true, true),
            Some("device"),
            device,
        );
    }

    // In the order they're listed: each group's root, then its folders, a
    // folder before what's in it.
    fn lists(&self) -> impl Iterator<Item = (&str, &Playlist)> {
        let mut lists: Vec<_> = self.playlists.iter().map(|(id, list)| (id.as_str(), list)).collect();
        lists.sort_by(|left, right| left.1.order.cmp(&right.1.order));
        lists.into_iter()
    }
}

fn file_track(
    file: AudioFile,
    root: &Path,
    prefix: &str,
    mount: Option<&Arc<Mount>>,
) -> Option<(Vec<String>, Track)> {
    let relative = file.path.strip_prefix(root).ok()?;
    let folders = relative
        .parent()?
        .iter()
        .map(|part| part.to_str().map(str::to_owned))
        .collect::<Option<Vec<_>>>()?;
    let id = format!("{prefix}{}", relative_id(relative)?);
    Some((
        folders,
        Track::File {
            id,
            file,
            root: root.to_path_buf(),
            mount: mount.cloned(),
        },
    ))
}

fn media_path(record: &Value) -> Option<&Path> {
    record["path"]
        .as_str()
        .filter(|path| !path.is_empty())
        .map(Path::new)
}

impl Track {
    pub(crate) fn id(&self) -> &str {
        match self {
            Self::File { id, .. } => id,
            Self::Media(value, _) => value["id"].as_str().unwrap_or_default(),
        }
    }

    // How much its file takes, in bytes; 0 when the host's item doesn't say.
    fn size(&self) -> u64 {
        match self {
            Self::File { file, .. } => file.size,
            Self::Media(value, _) => value["size"].as_u64().unwrap_or_default(),
        }
    }

    fn path(&self) -> Option<&Path> {
        match self {
            Self::File { file, .. } => Some(&file.path),
            Self::Media(record, _) => media_path(record),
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

    fn mount(&self) -> Option<&Mount> {
        match self {
            Self::File { mount, .. } | Self::Media(_, mount) => mount.as_deref(),
        }
    }

    fn is_available(&self) -> bool {
        self.mount().is_none_or(Mount::is_mounted)
    }

    fn deletable(&self) -> bool {
        self.mount().is_none_or(Mount::can_delete)
    }

    fn cached_tags(&self, include_cover: bool) -> Option<(metadata::Metadata, Option<String>)> {
        if !self.is_available() {
            return None;
        }
        let path = match self {
            // Use the same cache entry for the volume and its other ids.
            Self::File {
                file,
                mount: Some(_),
                ..
            } => &file.canonical,
            Self::File { file, .. } => &file.path,
            Self::Media(record, _) => media_path(record)?,
        };
        metadata::read_cached(path, self.mount().map(|mount| mount.serial), include_cover)
    }

    fn browse_tags(&self) -> Option<metadata::Metadata> {
        let info = self.cached_tags(false).map(|(info, _)| info);
        if !self.is_available() {
            return None;
        }
        match self {
            Self::File { .. } => info.map(clean_tags),
            Self::Media(record, _) => Some(clean_tags(with_media_tags(
                record,
                info.unwrap_or_default(),
            ))),
        }
    }

    pub(crate) fn track(&self) -> Option<Value> {
        if !self.is_available() {
            return None;
        }
        let (mut info, cover) = match self {
            Self::File { mount: Some(_), .. } => self.cached_tags(true).unwrap_or_default(),
            Self::File { file, .. } => {
                let mut info = metadata::read(&file.path, true);
                let cover = info
                    .cover
                    .take()
                    .and_then(|bytes| metadata::cover_url(&file.path, &bytes));
                (info, cover)
            }
            Self::Media(value, _) => {
                let (info, cover) = media_metadata(value, true);
                (with_media_tags(value, info), cover)
            }
        };
        if !self.is_available() {
            return None;
        }
        info.title = title_or_file_name(self, &info.title);
        let info = clean_tags(info);
        let artists = if info.artists.is_empty() {
            json!([{"id": "", "name": "Unknown"}])
        } else {
            json!(info.artists.iter().map(|name| json!({"id": name, "name": name})).collect::<Vec<_>>())
        };
        let mut track = json!({
            "id": self.id(), "title": info.title, "artists": artists,
            "durationMs": info.duration_ms, "deletable": self.deletable()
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
        Some(track)
    }

    // The folders it's in, below where it was found: "Artist/Album".
    pub(crate) fn folder(&self) -> String {
        match self {
            Self::File { file, root, .. } => file
                .path
                .parent()
                .and_then(|folder| folder.strip_prefix(root).ok())
                .and_then(relative_id)
                .unwrap_or_default(),
            Self::Media(value, _) => value["relativePath"]
                .as_str()
                .unwrap_or_default()
                .trim_matches('/')
                .to_owned(),
        }
    }

    // Its first artist, "" if it has none; read from the file's tags.
    pub(crate) fn artist(&self) -> Option<String> {
        if !self.is_available() {
            return None;
        }
        let artist = match self {
            Self::File { file, mount, .. } => {
                let info = if mount.is_some() {
                    self.cached_tags(false)
                        .map(|(info, _)| info)
                        .unwrap_or_default()
                } else {
                    metadata::read(&file.path, false)
                };
                info.artists.into_iter().next().unwrap_or_default()
            }
            Self::Media(value, _) => value["artist"]
                .as_str()
                .filter(|name| *name != "<unknown>")
                .unwrap_or_default()
                .to_owned(),
        };
        self.is_available().then_some(artist)
    }

    // Where it's kept, for the user to read (Track.location): the file's
    // path; for the host's item, its path, else the folder it's in.
    fn location(&self) -> Option<String> {
        match self {
            Self::File { file, .. } => Some(file.path.display().to_string()),
            Self::Media(value, _) => value["path"]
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
        Track::File { file, .. } => file
            .path
            .file_stem()
            .unwrap_or_default()
            .to_string_lossy()
            .into_owned(),
        Track::Media(..) => title.to_owned(),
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
            .and_then(|(path, bytes)| metadata::cover_url(path, &bytes))
            .or_else(|| record["coverUrl"].as_str().map(str::to_owned))
    } else {
        None
    };
    (info, cover)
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
    let library = Library::new(&tr, true);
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
        .chain(library.lists().filter_map(|(id, list)| {
            let available = || list.tracks.iter().filter(|track| track.is_available());
            let count = available().count();
            if count == 0 {
                return None;
            }
            let mut playlist = json!({
                "id": id, "title": list.title, "trackCount": count, "kind": "playlist"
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
            let size: u64 = available().map(Track::size).sum();
            if size > 0 {
                playlist["sizeBytes"] = json!(size);
            }
            Some(playlist)
        }))
        .collect();
    json!({"playlists": lists})
}

// Parent playlists repeat their children's tracks. Removable files may also
// have a configured-folder id, which keeps its place in the existing order.
fn unique_tracks(library: &Library) -> impl Iterator<Item = &Track> {
    let mut ids = HashSet::new();
    let mut paths = HashSet::new();
    library.lists().flat_map(|(_, list)| &list.tracks)
        .filter(move |track| {
            track.is_available()
                && ids.insert(track.id())
                && match track {
                    Track::File {
                        file,
                        mount: Some(_),
                        ..
                    } => paths.insert(&file.canonical),
                    _ => true,
                }
        })
}

pub(crate) fn pool(tr: impl Fn(&str) -> String) -> Vec<Track> {
    unique_tracks(&Library::new(tr, false)).cloned().collect()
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
    let library = Library::new(&tr, false);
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
    let releases: Vec<_> = releases
        .into_iter()
        .map(|(id, album)| {
            album.playlist(
                id,
                &album.tracks[0].0.track().unwrap_or_default()["coverUrl"],
            )
        })
        .collect();
    Some(json!({
        "id": name, "name": name, "albums": releases,
        "links": [], "similar": [], "popular": popular(name, count)
    }))
}

pub fn tracks(id: &str, tr: impl Fn(&str) -> String) -> Option<Value> {
    let library = Library::new(&tr, false);
    if let Some(playlist) = library.playlists.get(id) {
        let tracks: Vec<_> = playlist.tracks.iter().filter_map(Track::track).collect();
        return (!tracks.is_empty()).then(|| json!({"tracks": tracks}));
    }
    if id.starts_with(VOLUME_PREFIX) && config::host_library().is_some() {
        return None;
    }
    let tagged = browse_tracks(&library);
    if let Some(name) = id.strip_prefix(ARTIST_PREFIX).filter(|name| known_tag(name)) {
        let tracks: Vec<_> = tagged.iter()
            .filter(|(_, info)| credited(info, name))
            .filter_map(|(track, _)| track.track())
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
    let tracks: Vec<_> = album
        .tracks
        .iter()
        .filter_map(|(track, _)| track.track())
        .collect();
    Some(
        json!({"playlist": album.playlist(album_id, &tracks.first().unwrap_or(&Value::Null)["coverUrl"]), "tracks": tracks}),
    )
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
    let library = Library::new(&tr, false);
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
        .filter_map(Track::track)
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
        .map(|(id, album)| {
            album.playlist(
                id,
                &album.tracks[0].0.track().unwrap_or_default()["coverUrl"],
            )
        })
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
            Some(track) if !track.is_available() => {
                failed.push(json!({"trackId": id, "message": tr("Track not found")}));
            }
            Some(track) if !track.deletable() => {
                failed.push(json!({"trackId": id, "message": tr("Volume is read-only")}));
            }
            Some(Track::Media(record, mount)) => match record["uri"].as_str() {
                Some(uri) => {
                    host.push(json!({"trackId": id, "uri": uri}));
                    if let Some(mount) = mount {
                        mount.invalidate();
                    }
                }
                None => failed.push(json!({"trackId": id, "message": tr("Track not found")})),
            },
            Some(Track::File {
                file, root, mount, ..
            }) => {
                let path = &file.path;
                if let Some(mount) = mount {
                    // A cached entry may no longer name the file scanned, for
                    // example if a parent directory was replaced with a link.
                    if fs::canonicalize(path).ok().as_ref() != Some(&file.canonical)
                        || !mount.can_delete()
                    {
                        failed.push(json!({"trackId": id, "message": tr("Track not found")}));
                        continue;
                    }
                }
                match fs::remove_file(path) {
                    Ok(()) => {
                        if let Some(mount) = mount {
                            mount.invalidate();
                        }
                        deleted.push(json!(id));
                        let mut folder = path.parent();
                        while let Some(dir) =
                            folder.filter(|dir| dir.starts_with(root) && *dir != root.as_path())
                        {
                            if mount.as_ref().is_some_and(|mount| {
                                !mount.can_delete()
                                    || fs::canonicalize(dir).ok().as_ref() == Some(&mount.canonical)
                            }) {
                                break;
                            }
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
                }
            }
        }
    }
    json!({"deleted": deleted, "host": host, "failed": failed})
}

pub fn delete_tracks(ids: &[&str], tr: impl Fn(&str) -> String) -> Value {
    delete(&Library::new(&tr, false), ids, &tr)
}

/// None if there's no such playlist, or it isn't one to delete.
pub fn delete_playlist(id: &str, tr: impl Fn(&str) -> String) -> Option<Value> {
    let library = Library::new(&tr, false);
    let (_, list) = library.lists().find(|(key, list)| *key == id && list.deletable)?;
    let ids: Vec<&str> = list.tracks.iter().map(Track::id).collect();
    Some(delete(&library, &ids, &tr))
}

fn resolve_file(root: &Path, id: &str, mount: Option<&Mount>) -> Option<Value> {
    let path = Path::new(id);
    if !path
        .components()
        .all(|part| matches!(part, Component::Normal(_)))
    {
        return None;
    }
    if mount.is_some_and(|mount| !mount.is_mounted()) {
        return None;
    }
    let root = fs::canonicalize(root).ok()?;
    let resolved = fs::canonicalize(root.join(path)).ok()?;
    let other_mount = mount.is_none().then(|| path_mount(&resolved)).flatten();
    let mount = mount.or(other_mount.as_deref());
    if mount.is_some_and(|mount| !mount.is_mounted()) {
        return None;
    }
    if !resolved.starts_with(root) || !resolved.is_file() {
        return None;
    }
    let url = Url::from_file_path(&resolved).ok()?;
    let info = metadata::read(&resolved, false);
    if mount.is_some_and(|mount| !mount.is_mounted()) {
        return None;
    }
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

fn path_mount(path: &Path) -> Option<Arc<Mount>> {
    let volumes = VOLUMES.read().unwrap();
    mount_at(
        path,
        volumes
            .active
            .values()
            .map(|volume| &volume.mount)
            .chain(volumes.detached.values()),
    )
    .cloned()
}

pub fn resolve(id: &str) -> Option<Value> {
    if let Some(suffix) = id
        .strip_prefix(VOLUME_PREFIX)
        .filter(|_| config::host_library().is_some())
    {
        let (segment, path) = suffix.split_once('/')?;
        let mount = Arc::clone(&VOLUMES.read().unwrap().active.get(segment)?.mount);
        return resolve_file(&mount.path, path, Some(&mount));
    }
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
            let mount = media_path(record).and_then(|path| {
                path_mount(path).or_else(|| path_mount(&fs::canonicalize(path).ok()?))
            });
            if mount.as_ref().is_some_and(|mount| !mount.is_mounted()) {
                return None;
            }
            let (info, _) = media_metadata(record, false);
            if mount.as_ref().is_some_and(|mount| !mount.is_mounted()) {
                return None;
            }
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
        let root = Path::new(root);
        return resolve_file(root, path, path_mount(&root.join(path)).as_deref());
    }
    let root = config::music_root()?;
    resolve_file(&root, id, path_mount(&root.join(id)).as_deref())
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;

    #[test]
    fn folder_scan_reuses_directory_entries_and_stats_files_again() {
        let temp = tempfile::tempdir().unwrap();
        let root = temp.path();
        let nested = root.join("nested");
        let empty = nested.join("empty");
        fs::create_dir_all(&empty).unwrap();
        let empty_key = empty.canonicalize().unwrap();
        let track = nested.join("track.mp3");
        fs::write(&track, b"a").unwrap();
        let old = SystemTime::now() - Duration::from_secs(10);
        for path in [root, &nested, &empty] {
            fs::File::open(path).unwrap().set_modified(old).unwrap();
        }

        let cache = Mutex::default();
        let scan_and_publish = || {
            let mut folders = FolderScan::new(&cache);
            let files = scan(root, || true, &[], Some(&mut folders));
            folders.finish();
            files
        };
        let reads = || DIRECTORY_READS.with(std::cell::Cell::get);
        let before = reads();
        assert_eq!(scan_and_publish()[0].size, 1);
        assert_eq!(reads() - before, 3);
        fs::write(&track, b"abc").unwrap();
        assert_eq!(scan_and_publish()[0].size, 3);
        assert_eq!(reads() - before, 3);
        assert!(cache.lock().unwrap().entries.contains_key(&empty_key));

        fs::remove_dir(&empty).unwrap();
        assert_eq!(scan_and_publish()[0].size, 3);
        assert_eq!(reads() - before, 4);
        assert!(!cache.lock().unwrap().entries.contains_key(&empty_key));

        let mut older = FolderScan::new(&cache);
        scan(root, || true, &[], Some(&mut older));
        let mut indexed = FolderScan::new(&cache);
        indexed.indexed_root = Some(root.canonicalize().unwrap());
        let before = reads();
        assert!(scan(root, || true, &[], Some(&mut indexed)).is_empty());
        assert_eq!(reads(), before);
        indexed.finish();
        older.finish();
        assert!(cache.lock().unwrap().entries.is_empty());
    }
}
