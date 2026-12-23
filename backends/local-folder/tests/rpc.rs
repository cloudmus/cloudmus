use serde_json::{json, Value};
use std::collections::HashSet;
use std::fs;
use std::io::{BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};

struct Backend {
    process: Child,
    input: ChildStdin,
    output: BufReader<ChildStdout>,
    notifications: Vec<Value>,
}

impl Backend {
    fn start(config: &Path, music: Option<&Path>, index: Option<&Path>) -> Self {
        let mut command = Command::new(env!("CARGO_BIN_EXE_cloudmus-backend-local-folder"));
        command
            .env("XDG_CONFIG_HOME", config)
            .env("APPDATA", config)
            .env("XDG_CACHE_HOME", config)
            .env("LOCALAPPDATA", config)
            .env_remove("CLOUDMUS_LOCAL_FOLDER_MUSIC_DIR");
        if let Some(root) = music {
            command.env("CLOUDMUS_LOCAL_FOLDER_MUSIC_DIR", root);
        }
        let mut process = command
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .unwrap();
        let input = process.stdin.take().unwrap();
        let output = BufReader::new(process.stdout.take().unwrap());
        let mut backend = Self {
            process,
            input,
            output,
            notifications: Vec::new(),
        };
        let result = backend.call("initialize", json!({"locale": "ru_RU.UTF-8"}));
        assert_eq!(result["source"]["id"], "local-folder");
        assert_eq!(result["capabilities"]["hostMedia"], true);
        assert_eq!(result["capabilities"]["browse"]["artists"], true);
        assert_eq!(result["capabilities"]["browse"]["albums"], true);
        assert_ne!(
            result["source"]["description"],
            "Music files on this device"
        );
        assert_eq!(backend.notification()["params"]["scope"], "own");
        if let Some(index) = index {
            backend.call("media.setLibrary", json!({"path": index, "revision": 1}));
        }
        backend
    }

    // The next notification, kept on the way or still to come.
    fn notification(&mut self) -> Value {
        if !self.notifications.is_empty() {
            return self.notifications.remove(0);
        }
        let mut line = String::new();
        self.output.read_line(&mut line).unwrap();
        let message: Value = serde_json::from_str(&line).unwrap();
        assert!(message.get("id").is_none(), "{message}");
        message
    }

    // The next response; notifications on the way are kept.
    fn recv(&mut self) -> Value {
        loop {
            let mut line = String::new();
            self.output.read_line(&mut line).unwrap();
            let message: Value = serde_json::from_str(&line).unwrap();
            if message.get("id").is_some() {
                return message;
            }
            self.notifications.push(message);
        }
    }

    fn send(&mut self, method: &str, params: Value) -> Value {
        writeln!(
            self.input,
            "{}",
            json!({"jsonrpc": "2.0", "id": 7, "method": method, "params": params})
        )
        .unwrap();
        self.recv()
    }

    fn call(&mut self, method: &str, params: Value) -> Value {
        let response = self.send(method, params);
        assert_eq!(response["id"], 7);
        assert!(response.get("result").is_some(), "{response}");
        response["result"].clone()
    }
}

impl Drop for Backend {
    fn drop(&mut self) {
        let _ = self.process.kill();
        let _ = self.process.wait();
    }
}

fn write_file(root: &Path, relative: &str, contents: &[u8]) -> PathBuf {
    let path = root.join(relative);
    fs::create_dir_all(path.parent().unwrap()).unwrap();
    fs::write(&path, contents).unwrap();
    path
}

#[test]
fn list_tracks_sees_nested_changes_and_the_current_music_folder() {
    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("original");
    let original = write_file(&root, "artist/album/original.mp3", b"");
    let album = original.parent().unwrap();
    #[cfg(unix)]
    fs::File::open(album)
        .unwrap()
        .set_modified(std::time::SystemTime::now() - std::time::Duration::from_secs(10))
        .unwrap();
    let mut backend = Backend::start(temp.path(), None, None);
    backend.call("settings.update", json!({"values": {"musicDir": root}}));
    let list = |backend: &mut Backend| {
        backend.call("catalog.listTracks", json!({"playlistId": "artist/album"}))
    };
    assert_eq!(
        track_ids(&list(&mut backend)["tracks"]),
        ["artist/album/original.mp3"]
    );

    let added = write_file(album, "new-folder/added.mp3", b"");
    assert_eq!(
        track_ids(&list(&mut backend)["tracks"]),
        [
            "artist/album/new-folder/added.mp3",
            "artist/album/original.mp3"
        ]
    );
    fs::rename(added.parent().unwrap(), album.join("renamed-folder")).unwrap();
    assert_eq!(
        track_ids(&list(&mut backend)["tracks"]),
        [
            "artist/album/original.mp3",
            "artist/album/renamed-folder/added.mp3"
        ]
    );
    fs::remove_dir_all(album.join("renamed-folder")).unwrap();
    assert_eq!(
        track_ids(&list(&mut backend)["tracks"]),
        ["artist/album/original.mp3"]
    );

    let other = temp.path().join("other");
    write_file(&other, "artist/album/other.mp3", b"");
    backend.call("settings.update", json!({"values": {"musicDir": other}}));
    assert_eq!(
        track_ids(&list(&mut backend)["tracks"]),
        ["artist/album/other.mp3"]
    );
}

#[test]
fn complete_host_index_stands_in_for_the_shared_save_folder() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    let root = music.join("CloudMus");
    let album = root.join("Artist/Album");
    let own = write_file(&album, "own.mp3", b"");
    let device = write_file(&album, "device.mp3", b"");
    let unindexed = write_file(&album, "unindexed.mp3", b"");
    let own_id = "@android/media/external/audio/media/1";
    let device_id = "@android/media/external/audio/media/2";
    let relative_path = "Music/CloudMus/Artist/Album/";
    let own_item = json!({
        "id": own_id, "own": true, "path": own, "relativePath": relative_path,
        "uri": "content://media/external/audio/media/1"
    });
    let device_item = json!({
        "id": device_id, "own": false, "path": device, "relativePath": relative_path,
        "uri": "content://media/external/audio/media/2"
    });
    let mut data = json!({"scope": "all", "folders": [], "items": [own_item, device_item]});
    let index = write_file(temp.path(), "library.json", data.to_string().as_bytes());
    let mut backend = Backend::start(temp.path(), None, Some(&index));
    let list =
        |backend: &mut Backend, id| backend.call("catalog.listTracks", json!({"playlistId": id}));
    let set_folder = |backend: &mut Backend, root: &Path, device_music: bool| {
        backend.call(
            "settings.update",
            json!({"values": {"musicDir": root, "deviceMusic": device_music}}),
        );
    };

    set_folder(&mut backend, &root, false);
    let old = list(&mut backend, "Artist/Album");
    assert!(track_ids(&old["tracks"]).contains(&"Artist/Album/unindexed.mp3"));
    set_folder(&mut backend, &root, true);
    assert_eq!(
        track_ids(&list(&mut backend, "@android/saved-media/Artist/Album")["tracks"]),
        [own_id]
    );
    assert_eq!(
        track_ids(
            &list(
                &mut backend,
                "@android/device-media/Music/CloudMus/Artist/Album"
            )["tracks"]
        ),
        [device_id]
    );
    assert_eq!(
        backend.send("catalog.listTracks", json!({"playlistId": "Artist/Album"}))["error"]["code"],
        1300
    );
    for (id, url) in [
        (
            "Artist/Album/unindexed.mp3",
            url::Url::from_file_path(unindexed).unwrap().to_string(),
        ),
        (own_id, "content://media/external/audio/media/1".into()),
    ] {
        assert_eq!(
            backend.call("playback.resolveStream", json!({"trackId": id}))["stream"]["url"],
            url
        );
    }

    for (folder, playlist, track) in [
        (
            &music,
            "CloudMus/Artist/Album",
            "CloudMus/Artist/Album/unindexed.mp3",
        ),
        (&album, "__root__", "unindexed.mp3"),
    ] {
        set_folder(&mut backend, folder, true);
        assert!(track_ids(&list(&mut backend, playlist)["tracks"]).contains(&track));
    }
    set_folder(&mut backend, &root, true);
    data["scope"] = json!("own");
    fs::write(&index, data.to_string()).unwrap();
    backend.call("media.setLibrary", json!({"path": index, "revision": 2}));
    assert!(track_ids(&list(&mut backend, "Artist/Album")["tracks"])
        .contains(&"Artist/Album/unindexed.mp3"));

    data["scope"] = json!("all");
    data["items"][0]["path"] = json!(temp
        .path()
        .join("another/Music/CloudMus/Artist/Album/own.mp3"));
    fs::write(&index, data.to_string()).unwrap();
    backend.call("media.setLibrary", json!({"path": index, "revision": 3}));
    assert!(track_ids(&list(&mut backend, "Artist/Album")["tracks"])
        .contains(&"Artist/Album/unindexed.mp3"));
}

#[test]
fn lists_nested_and_loose_tracks_and_resolves_webm() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Музыка");
    let sample = write_file(
        &music,
        "Альбом/Live/Моя песня.WEBM",
        include_bytes!("data/sample.webm"),
    );
    write_file(&music, "Альбом/Bad.flac", b"bad tags");
    write_file(&music, "loose.mp3", b"");
    write_file(&music, "Ignored.mkv", b"");
    write_file(temp.path(), "outside/escape.flac", b"");
    #[cfg(unix)]
    std::os::unix::fs::symlink(temp.path().join("outside"), music.join("escape")).unwrap();

    let mut backend = Backend::start(temp.path(), Some(&music), None);
    let result = backend.call("catalog.listPlaylists", json!({}));
    let playlists = result["playlists"].as_array().unwrap();
    // All of it first, then each folder with what's under it, a folder
    // inside another listed under it.
    let summary: Vec<_> = playlists
        .iter()
        .map(|list| {
            (
                list["id"].as_str().unwrap(),
                list["trackCount"].as_i64().unwrap(),
                list["parentId"].as_str(),
            )
        })
        .collect();
    assert_eq!(
        summary,
        [
            ("__wave__", 0, None),
            ("__root__", 3, None),
            ("Альбом", 2, None),
            ("Альбом/Live", 1, Some("Альбом"))
        ]
    );
    assert_eq!(playlists[0]["kind"], "radioStation");
    assert_ne!(playlists[1]["title"], "All music");
    // A folder's files with everything under it; the wave has none.
    let webm = include_bytes!("data/sample.webm").len() as u64;
    let sizes: Vec<_> = playlists.iter().map(|list| list["sizeBytes"].as_u64()).collect();
    assert_eq!(sizes, [None, Some(webm + 8), Some(webm + 8), Some(webm)]);

    let result = backend.call("catalog.listTracks", json!({"playlistId": "Альбом"}));
    let tracks = result["tracks"].as_array().unwrap();
    assert_eq!(tracks[0]["title"], "Bad");
    assert!(tracks[0]["bitrateKbps"].is_null());
    assert_eq!(tracks[1]["id"], "Альбом/Live/Моя песня.WEBM");
    assert_eq!(tracks[1]["title"], "Моя песня");
    assert_eq!(tracks[1]["codec"], "opus");
    assert!(tracks[1]["durationMs"].as_u64().unwrap() > 250);
    assert!(tracks[1]["bitrateKbps"].as_u64().unwrap() > 0);
    assert_eq!(tracks[1]["location"], sample.display().to_string());

    let stream = backend.call(
        "playback.resolveStream",
        json!({"trackId": tracks[1]["id"]}),
    );
    assert_eq!(
        stream["stream"]["url"],
        url::Url::from_file_path(sample).unwrap().as_str()
    );
    assert_eq!(stream["stream"]["mimeType"], "audio/webm");
    assert_eq!(
        backend.call("playback.play", json!({"trackId": tracks[1]["id"]}))["accepted"],
        true
    );
    let notification = backend.notification();
    assert_eq!(notification["method"], "track/streamReady");
    assert_eq!(notification["params"]["requestId"], 7);
    assert_eq!(notification["params"]["stream"], stream["stream"]);
    assert_eq!(
        backend.send(
            "playback.resolveStream",
            json!({"trackId":"../outside/escape.flac"})
        )["error"]["code"],
        1300
    );
    assert_eq!(
        backend.send(
            "playback.resolveStream",
            json!({"trackId":"escape/escape.flac"})
        )["error"]["code"],
        1300
    );
}

#[test]
fn settings_preserve_legacy_music_folder_and_other_config() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("My Music");
    let replacement = temp.path().join("New Music");
    write_file(&music, "track.mp3", b"");
    fs::create_dir(&replacement).unwrap();
    let config = write_file(
        temp.path(),
        "cloudmus/backends/local-folder/config.json",
        json!({"musicDir": music, "other": true})
            .to_string()
            .as_bytes(),
    );

    let mut backend = Backend::start(temp.path(), None, None);
    let fields = backend.call("settings.describe", json!({}));
    assert_eq!(fields["fields"][0]["value"], json!(music));
    assert_eq!(
        backend.call("catalog.listPlaylists", json!({}))["playlists"][1]["trackCount"],
        1
    );
    assert_eq!(
        backend.send(
            "settings.update",
            json!({"values":{"musicDir": music.join("missing")}})
        )["error"]["data"]["key"],
        "musicDir"
    );
    backend.call(
        "settings.update",
        json!({"values":{"musicDir": replacement}}),
    );
    let stored: Value = serde_json::from_slice(&fs::read(config).unwrap()).unwrap();
    assert_eq!(
        stored,
        json!({"settings":{"musicDir": replacement}, "other": true})
    );
}

#[test]
fn android_includes_managed_roots_and_media_as_distinct_inputs() {
    let temp = tempfile::tempdir().unwrap();
    let library = temp.path().join("Shared");
    let saved = write_file(&library, "offline.mp3", b"");
    let published = write_file(
        temp.path(),
        "Music/published.webm",
        include_bytes!("data/sample.webm"),
    );
    // Another app's file, which the app may read too.
    let device = write_file(
        temp.path(),
        "Download/device.webm",
        include_bytes!("data/sample.webm"),
    );
    let cover = url::Url::from_file_path(temp.path().join("cover.jpg")).unwrap();
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "all",
        "folders": [{"id": "internal", "path": library}],
        "items": [
            {"id": "@android/media/external/audio/media/1", "own": true,
                "path": saved, "uri": "content://media/external/audio/media/1"},
            {"id": "@android/media/external/audio/media/2", "own": false,
                "title":"Device song", "mimeType":"audio/mp4", "uri":"content://media/external/audio/media/2",
                "path": device},
            {"id": "@android/media/external/audio/media/3", "own": true,
                "title":"Older saved song", "mimeType":"audio/webm", "uri":"content://media/external/audio/media/3",
                "path": published},
            {"id": "@android/media/external/audio/media/4", "own": true,
                "title":"Scoped song", "mimeType":"audio/ogg", "uri":"content://media/external/audio/media/4",
                "coverUrl": cover.as_str(), "codec": "opus", "bitrateKbps": 128},
            {"id": "@android/media/external/audio/media/5", "own": true,
                "title":"Nested song", "mimeType":"audio/mpeg", "uri":"content://media/external/audio/media/5",
                "relativePath": "Music/CloudMus/Artist/Album/", "size": 4096}
        ]
    }).to_string().as_bytes());
    let mut backend = Backend::start(temp.path(), None, Some(&index));
    // Only what the app saved, until device music is switched on; Device
    // music is there to be asked for, as the Wave is.
    let result = backend.call("catalog.listPlaylists", json!({}));
    let lists = result["playlists"].as_array().unwrap();
    let summary: Vec<_> = lists
        .iter()
        .map(|list| (list["id"].as_str().unwrap(), list["parentId"].as_str()))
        .collect();
    assert_eq!(
        summary,
        [
            ("__wave__", None),
            ("@android/device-media", None),
            ("@android/saved-media", None),
            ("@android/saved-media/Artist", Some("@android/saved-media")),
            ("@android/saved-media/Artist/Album", Some("@android/saved-media/Artist"))
        ]
    );
    assert_eq!(lists[4]["title"], "Album");
    assert_eq!(lists[4]["sizeBytes"], 4096);
    for list in &lists[..2] {
        assert_eq!(list["offer"]["accept"]["values"], json!({"deviceMusic": true}));
        assert_eq!(list["offer"]["decline"]["values"], json!({"deviceMusic": false}));
        assert!(!list["offer"]["question"].as_str().unwrap().is_empty());
    }
    assert_eq!(lists[1]["trackCount"], 0);
    assert!(lists[2..].iter().all(|list| list.get("offer").is_none()));
    let fields = backend.call("settings.describe", json!({}))["fields"].clone();
    assert!(fields.as_array().unwrap().iter().any(|field| field["key"] == "deviceMusic"));
    backend.call("settings.update", json!({"values": {"deviceMusic": true}}));
    assert_eq!(backend.notification()["params"]["scope"], "all");
    let result = backend.call("catalog.listPlaylists", json!({}));
    let ids: Vec<_> = result["playlists"]
        .as_array()
        .unwrap()
        .iter()
        .map(|list| list["id"].as_str().unwrap())
        .collect();
    assert_eq!(
        ids,
        [
            "__wave__",
            "@android/saved-media",
            "@android/saved-media/Artist",
            "@android/saved-media/Artist/Album",
            "@android/device-media"
        ]
    );
    let device = result["playlists"]
        .as_array()
        .unwrap()
        .iter()
        .find(|list| list["id"] == "@android/device-media")
        .unwrap()
        .clone();
    assert_eq!(device["featured"], true);
    // Answered: nothing asks any more.
    assert!(result["playlists"]
        .as_array()
        .unwrap()
        .iter()
        .all(|list| list.get("offer").is_none()));
    let result = backend.call(
        "catalog.listTracks",
        json!({"playlistId":"@android/device-media"}),
    );
    assert_eq!(result["tracks"][0]["title"], "Device song");
    assert_eq!(result["tracks"][0]["codec"], "opus");
    let result = backend.call(
        "catalog.listTracks",
        json!({"playlistId":"@android/saved-media"}),
    );
    let track = &result["tracks"][0];
    assert_eq!(track["id"], "@android/internal/offline.mp3");
    assert_eq!(
        backend.call("playback.resolveStream", json!({"trackId": track["id"]}))["stream"]
            ["mimeType"],
        "audio/mpeg"
    );
    let stream = backend.call(
        "playback.resolveStream",
        json!({"trackId":"@android/media/external/audio/media/2"}),
    );
    assert_eq!(
        stream["stream"]["url"],
        "content://media/external/audio/media/2"
    );
    let result = backend.call(
        "catalog.listTracks",
        json!({"playlistId":"@android/saved-media"}),
    );
    let tracks = result["tracks"].as_array().unwrap();
    // The app's folder's file, then what MediaStore has of the app's.
    assert_eq!(tracks.len(), 4);
    assert_eq!(tracks[0]["id"], "@android/internal/offline.mp3");
    assert_eq!(tracks[1]["codec"], "opus");
    assert!(tracks[1]["bitrateKbps"].as_u64().unwrap() > 0);
    assert_eq!(tracks[2]["coverUrl"], cover.as_str());
    assert_eq!(tracks[2]["codec"], "opus");
    assert_eq!(tracks[2]["bitrateKbps"], 128);
    assert_eq!(tracks[3]["title"], "Nested song");
    assert_eq!(tracks[3]["location"], "Music/CloudMus/Artist/Album/");
    assert_eq!(tracks[1]["location"], published.display().to_string());
    for track in &tracks[..3] {
        let result = backend.call("playback.resolveStream", json!({"trackId": track["id"]}));
        assert_eq!(result["stream"]["codec"], track["codec"]);
        assert_eq!(result["stream"]["bitrateKbps"], track["bitrateKbps"]);
    }
}

// "Only mine": Device music goes, the Wave stays for what the app keeps,
// and neither asks again, after a restart too.
#[test]
fn only_my_music_is_an_answer_that_is_kept() {
    let temp = tempfile::tempdir().unwrap();
    let library = temp.path().join("Shared");
    write_file(&library, "offline.mp3", b"");
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own",
        "folders": [{"id": "internal", "path": library}],
        "items": []
    }).to_string().as_bytes());
    let ids = |backend: &mut Backend| -> Vec<(String, bool)> {
        backend.call("catalog.listPlaylists", json!({}))["playlists"]
            .as_array()
            .unwrap()
            .iter()
            .map(|list| (list["id"].as_str().unwrap().to_owned(), list.get("offer").is_some()))
            .collect()
    };
    let mut backend = Backend::start(temp.path(), None, Some(&index));
    assert_eq!(ids(&mut backend)[..2], [("__wave__".into(), true), ("@android/device-media".into(), true)]);
    backend.call("settings.update", json!({"values": {"deviceMusic": false}}));
    assert_eq!(backend.notification()["params"]["scope"], "own");
    let after = ids(&mut backend);
    assert_eq!(after[0], ("__wave__".into(), false));
    assert!(after.iter().all(|(id, offer)| id != "@android/device-media" && !offer));
    drop(backend);

    let mut backend = Backend::start(temp.path(), None, Some(&index));
    assert_eq!(ids(&mut backend), after);
    let fields = backend.call("settings.describe", json!({}))["fields"].clone();
    let field = fields.as_array().unwrap().iter().find(|field| field["key"] == "deviceMusic").unwrap().clone();
    assert_eq!(field["value"], false);
}

// Without a host library (a desktop) nothing is offered.
#[test]
fn a_desktop_is_offered_nothing() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    write_file(&music, "song.mp3", b"");
    let mut backend = Backend::start(temp.path(), Some(&music), None);
    let result = backend.call("catalog.listPlaylists", json!({}));
    let lists = result["playlists"].as_array().unwrap();
    assert!(!lists.is_empty());
    assert!(lists.iter().all(|list| list.get("offer").is_none() && list["id"] != "@android/device-media"));
}

#[test]
fn deletes_tracks_and_folders_and_hands_back_host_items() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    let single = write_file(&music, "Artist/Single/one.mp3", b"");
    write_file(&music, "Artist/Album/two.mp3", b"");
    write_file(&music, "Artist/Album/three.mp3", b"");
    write_file(&music, "Other/four.mp3", b"");
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own", "folders": [],
        "items": [{"id": "@android/media/external/audio/media/9", "own": true, "title": "Saved",
            "uri": "content://media/external/audio/media/9", "relativePath": "Music/CloudMus/"}]
    }).to_string().as_bytes());
    let mut backend = Backend::start(temp.path(), Some(&music), Some(&index));
    let lists = backend.call("catalog.listPlaylists", json!({}))["playlists"].clone();
    let deletable = |id: &str| {
        lists.as_array().unwrap().iter().find(|list| list["id"] == id).unwrap()["deletable"] == true
    };
    assert!(!deletable("__root__"));
    assert!(deletable("@android/saved-media"));
    assert!(deletable("Artist/Album"));

    // One track: its folder, left empty, goes with it; the parent stays.
    let result = backend.call("catalog.deleteTracks", json!({"trackIds": ["Artist/Single/one.mp3", "missing.mp3"]}));
    assert_eq!(result["deleted"], json!(["Artist/Single/one.mp3"]));
    assert_eq!(result["failed"][0]["trackId"], "missing.mp3");
    assert!(!single.exists() && !music.join("Artist/Single").exists());
    assert!(music.join("Artist").is_dir());

    // A folder with what's in it.
    let result = backend.call("catalog.deletePlaylist", json!({"playlistId": "Artist"}));
    assert_eq!(result["deleted"].as_array().unwrap().len(), 2);
    assert!(!music.join("Artist").exists());
    assert!(music.join("Other/four.mp3").exists());
    assert_eq!(
        backend.send("catalog.deletePlaylist", json!({"playlistId": "__root__"}))["error"]["code"],
        1300
    );

    // What the front's library keeps, the front deletes.
    let result = backend.call(
        "catalog.deleteTracks",
        json!({"trackIds": ["@android/media/external/audio/media/9"]}),
    );
    assert_eq!(result["host"][0]["uri"], "content://media/external/audio/media/9");
    assert_eq!(result["deleted"], json!([]));
}

#[test]
fn the_wave_plays_everything_once_then_anything() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    let mut all = Vec::new();
    for folder in ["A/One", "A/Two", "B/Three"] {
        for n in 0..6 {
            write_file(&music, &format!("{folder}/{n}.mp3"), b"");
            all.push(format!("{folder}/{n}.mp3"));
        }
    }
    let mut backend = Backend::start(temp.path(), Some(&music), None);
    let ids = |tracks: &Value| -> Vec<String> {
        tracks.as_array().unwrap().iter().map(|track| track["id"].as_str().unwrap().to_owned()).collect()
    };

    // Not what was played lately, while there's other music.
    let recent = &all[..4];
    let result = backend.call("catalog.startRadio", json!({"seed": "__wave__", "recentTrackIds": recent}));
    assert_eq!(result["stationId"], "wave");
    let first = ids(&result["initialTracks"]);
    assert_eq!(first.len(), 10);
    assert!(first.iter().all(|id| !recent.contains(id)));

    // Near the end of the queue it sends more, none it has sent: the
    // rest of what wasn't played lately, then — nothing else left — what was.
    backend.call("feedback.trackStarted", json!({"trackId": first[8], "queuedAfter": 1}));
    let event = backend.notification();
    assert_eq!(event["method"], "radio/tracksAdded");
    assert!(event["params"].get("replaceUpcoming").is_none());
    let more = ids(&event["params"]["tracks"]);
    assert_eq!(more.len(), 7);
    assert!(more.iter().all(|id| !first.contains(id)));
    assert!(more[..4].iter().all(|id| !recent.contains(id)));
    assert!(more[4..].iter().all(|id| recent.contains(id)));

    // A skip changes nothing queued, it was picked at random anyway.
    backend.call("feedback.skip", json!({"trackId": more[0], "playedMs": 1000}));
    backend.call("feedback.skip", json!({"trackId": first[0], "playedMs": 1000, "deferred": true}));
    backend.call("feedback.trackStarted", json!({"trackId": more[1], "queuedAfter": 5}));
    assert!(backend.notifications.is_empty());

    // All of it served: round again, at random, from all of it but the last.
    backend.call("feedback.trackStarted", json!({"trackId": more[6], "queuedAfter": 0}));
    let again = ids(&backend.notification()["params"]["tracks"]);
    let unique: HashSet<&String> = again.iter().collect();
    assert_eq!(again.len(), 8);
    assert_eq!(unique.len(), 8);
    assert!(again.iter().all(|id| all.contains(id)));
    assert_ne!(again[0], more[6]);

    assert_eq!(
        backend.send("catalog.startRadio", json!({"seed": "A/One"}))["error"]["code"],
        1300
    );
}

fn tagged_wav(root: &Path, file: &str, fields: &[(&str, &str)]) -> PathBuf {
    use id3::TagLike;

    // A small PCM WAV keeps the tags on the same read path as real files.
    let mut wav = b"RIFF".to_vec();
    wav.extend_from_slice(&196u32.to_le_bytes());
    wav.extend_from_slice(b"WAVEfmt ");
    wav.extend_from_slice(&[
        16, 0, 0, 0, 1, 0, 1, 0, 0x40, 0x1f, 0, 0, 0x80, 0x3e, 0, 0, 2, 0, 16, 0,
    ]);
    wav.extend_from_slice(b"data");
    wav.extend_from_slice(&160u32.to_le_bytes());
    wav.resize(204, 0);
    let path = write_file(root, file, &wav);
    let mut tag = id3::Tag::new();
    for &(id, value) in fields {
        tag.set_text(id, value);
    }
    tag.write_to_path(&path, id3::Version::Id3v24).unwrap();
    path
}

#[test]
fn browses_tagged_albums_and_all_of_an_artists_tracks() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    let common = [("TALB", "Shared title"), ("TPE2", "Ada"), ("TDRC", "2024")];
    let first = tagged_wav(&music, "Ada/Z.wav", &[
        &common[..],
        &[("TPE1", "Ada\0Béa"), ("TPOS", "1/2"), ("TRCK", "1/9")],
    ].concat());
    tagged_wav(&music, "Ada/A.wav", &[
        &common[..], &[("TPE1", "Ada"), ("TPOS", "1"), ("TRCK", "2")],
    ].concat());
    tagged_wav(&music, "Ada/Disc 2/A.wav", &[
        &common[..], &[("TPE1", "Ada"), ("TPOS", "2"), ("TRCK", "1")],
    ].concat());
    tagged_wav(&music, "Ada/Earlier.wav", &[
        ("TALB", "Older title"), ("TPE1", "Ada"), ("TDRC", "1999"),
    ]);
    tagged_wav(&music, "Other/Nested/Song.wav", &[
        ("TALB", "Shared title"), ("TPE1", "Cy"), ("TPE2", "Cy"),
    ]);
    let mut tag = id3::Tag::read_from_path(&first).unwrap();
    use id3::TagLike;
    tag.add_frame(id3::frame::Picture {
        mime_type: "image/png".into(),
        picture_type: id3::frame::PictureType::CoverFront,
        description: String::new(),
        data: b"\x89PNG\r\n\x1a\n".to_vec(),
    });
    tag.write_to_path(&first, id3::Version::Id3v24).unwrap();

    let mut backend = Backend::start(temp.path(), Some(&music), None);
    let ada = backend.call("catalog.getArtist", json!({"artistId": "Ada"}));
    let albums = ada["albums"].as_array().unwrap();
    assert_eq!(albums.len(), 2);
    assert_eq!(albums[0]["title"], "Shared title");
    assert_eq!(albums[0]["year"], 2024);
    assert_eq!(albums[0]["trackCount"], 3);
    assert_eq!(albums[0]["coverIcon"], "album");
    assert!(albums[0]["coverUrl"].as_str().unwrap().starts_with("file:"));
    assert_eq!(albums[0]["artists"], json!([{"id": "Ada", "name": "Ada"}]));
    assert_eq!(albums[1]["year"], 1999);
    assert_eq!(ada["popular"]["trackCount"], 4);
    let cy = backend.call("catalog.getArtist", json!({"artistId": "Cy"}));
    assert_ne!(cy["albums"][0]["id"], albums[0]["id"]);
    let album = backend.call("catalog.listTracks", json!({"playlistId": albums[0]["id"]}));
    assert_eq!(album["playlist"], albums[0]);
    let files: Vec<_> = album["tracks"].as_array().unwrap().iter()
        .map(|track| track["id"].as_str().unwrap()).collect();
    assert_eq!(files, ["Ada/Z.wav", "Ada/A.wav", "Ada/Disc 2/A.wav"]);
    assert_eq!(album["tracks"][0]["album"]["id"], albums[0]["id"]);
    let legacy = backend.call("catalog.listTracks", json!({"playlistId": "Shared title"}));
    assert_eq!(legacy["playlist"], album["playlist"]);
    let bea = backend.call("catalog.getArtist", json!({"artistId": "Béa"}));
    assert_eq!(bea["popular"]["id"], "@artist/Béa");
    assert_eq!(bea["popular"]["kind"], "artistTracks");
    assert_eq!(bea["popular"]["title"], "Béa");
    let popular = backend.call("catalog.listTracks", json!({"playlistId": bea["popular"]["id"]}));
    assert_eq!(popular["tracks"], json!([album["tracks"][0]]));

    // Change tags and then delete the file within the same backend session.
    tagged_wav(&music, "Ada/Z.wav", &[("TPE1", "Changed artist")]);
    assert_eq!(backend.send("catalog.getArtist", json!({"artistId": "Béa"}))["error"]["code"], 1300);
    assert_eq!(backend.call("catalog.getArtist", json!({"artistId": "Changed artist"}))["popular"]["trackCount"], 1);
    fs::remove_file(first).unwrap();
    assert_eq!(backend.send("catalog.listTracks", json!({"playlistId": "@artist/Changed artist"}))["error"]["code"], 1300);
}

#[test]
fn uses_folder_identity_for_albums_without_an_album_artist() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    tagged_wav(&music, "First/One.wav", &[("TALB", "Debut"), ("TPE1", "First")]);
    tagged_wav(&music, "Second/One.wav", &[("TALB", "Debut"), ("TPE1", "Second")]);
    tagged_wav(&music, "@artist/First/Plain.wav", &[]);
    let mut backend = Backend::start(temp.path(), Some(&music), None);
    let first = backend.call("catalog.getArtist", json!({"artistId": "First"}));
    let second = backend.call("catalog.getArtist", json!({"artistId": "Second"}));
    assert_ne!(first["albums"][0]["id"], second["albums"][0]["id"]);
    let popular = backend.call("catalog.listTracks", json!({"playlistId": "@artist/First"}));
    assert_eq!(popular["tracks"][0]["id"], "First/One.wav");
    let folders = backend.call("catalog.listPlaylists", json!({}));
    let folder = folders["playlists"].as_array().unwrap().iter()
        .find(|folder| folder["parentId"] == "@artist").unwrap();
    let plain = backend.call("catalog.listTracks", json!({"playlistId": folder["id"]}));
    assert_eq!(plain["tracks"][0]["artists"], json!([{"id": "", "name": "Unknown"}]));
    assert!(plain["tracks"][0].get("album").is_none());
    assert_eq!(backend.send("catalog.getArtist", json!({"artistId": ""}))["error"]["code"], 1300);
}

#[test]
fn browses_media_store_tracks_without_readable_files() {
    let temp = tempfile::tempdir().unwrap();
    let id = "@android/media/external/audio/media/1";
    let cover = "content://media/external/audio/albumart/1";
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own",
        "items": [{
            "id": id, "uri": "content://media/external/audio/media/1", "own": true,
            "title": "Host track", "artist": "Host artist", "album": "Host album",
            "relativePath": "Music/CloudMus/Artist/Album/", "coverUrl": cover
        }]
    }).to_string().as_bytes());
    let mut backend = Backend::start(temp.path(), None, Some(&index));
    let artist = backend.call("catalog.getArtist", json!({"artistId": "Host artist"}));
    assert_eq!(artist["popular"]["trackCount"], 1);
    assert_eq!(artist["albums"][0]["coverUrl"], cover);
    let album_id = &artist["albums"][0]["id"];
    let album = backend.call("catalog.listTracks", json!({"playlistId": album_id}));
    assert_eq!(album["tracks"][0]["id"], id);
    assert_eq!(album["tracks"][0]["album"]["id"], *album_id);

    fs::write(&index, br#"{"scope":"own","items":[]}"#).unwrap();
    backend.call("media.setLibrary", json!({"path": index, "revision": 2}));
    assert_eq!(backend.send("catalog.getArtist", json!({"artistId": "Host artist"}))["error"]["code"], 1300);
    assert_eq!(backend.send("catalog.listTracks", json!({"playlistId": album_id}))["error"]["code"], 1300);
}

#[test]
fn search_returns_ranked_tracks_albums_and_artists() {
    let temp = tempfile::tempdir().unwrap();
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own", "folders": [], "items": [
            {"id": "@android/media/external/audio/media/1", "own": true,
             "title": "Abc Song", "artist": "Zed", "album": "Album One",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/1"},
            {"id": "@android/media/external/audio/media/2", "own": true,
             "title": "Song Two", "artist": "ABC Band", "album": "Album One",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/2"},
            {"id": "@android/media/external/audio/media/3", "own": true,
             "title": "Something abc else", "artist": "Other", "album": "Other Album",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/3"},
            {"id": "@android/media/external/audio/media/4", "own": true,
             "title": "abc", "artist": "Plain", "album": "Other Album",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/4"}
        ]
    }).to_string().as_bytes());

    let mut backend = Backend::start(temp.path(), None, Some(&index));
    let caps = backend.call("initialize", json!({"locale": "en"}));
    assert_eq!(caps["capabilities"]["browse"]["search"], true);

    let result = backend.call("catalog.search", json!({"query": "abc"}));
    let tracks = result["tracks"].as_array().unwrap();
    assert_eq!(tracks.len(), 4);
    // exact title, then prefix, then the rest (stable by folded title, then id)
    assert_eq!(tracks[0]["title"], "abc");
    assert_eq!(tracks[1]["title"], "Abc Song");
    assert_eq!(tracks[2]["title"], "Something abc else");
    assert_eq!(tracks[3]["title"], "Song Two");

    // double spaces do not break exact ranking
    let exact = backend.call("catalog.search", json!({"query": "abc  song"}));
    let exact_tracks = exact["tracks"].as_array().unwrap();
    assert_eq!(exact_tracks[0]["title"], "Abc Song");

    let albums = result["albums"].as_array().unwrap();
    assert!(albums.iter().any(|album| album["title"] == "Album One"));
    let artists = result["artists"].as_array().unwrap();
    assert!(artists.iter().any(|artist| artist["name"] == "ABC Band"));
}

#[test]
fn search_matches_two_words_case_and_yo_and_filename_fallback() {
    let temp = tempfile::tempdir().unwrap();
    let music = temp.path().join("Music");
    write_file(&music, "без-тегов/МояПесня.mp3", b"");
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own", "folders": [], "items": [
            {"id": "@android/media/external/audio/media/10", "own": true,
             "title": "Песня про ёжика", "artist": "Лесной Хор", "album": "Сказки",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/10"},
            {"id": "@android/media/external/audio/media/11", "own": true,
             "title": "Другая", "artist": "Иван", "album": "Сказки",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/11"}
        ]
    }).to_string().as_bytes());

    let mut backend = Backend::start(temp.path(), Some(&music), Some(&index));

    let result = backend.call("catalog.search", json!({"query": "иван другая"}));
    let tracks = result["tracks"].as_array().unwrap();
    assert_eq!(tracks.len(), 1);
    assert_eq!(tracks[0]["title"], "Другая");

    let result = backend.call("catalog.search", json!({"query": "ЕЖИКА"}));
    let tracks = result["tracks"].as_array().unwrap();
    assert_eq!(tracks.len(), 1);
    assert_eq!(tracks[0]["title"], "Песня про ёжика");

    let result = backend.call("catalog.search", json!({"query": "мояпесня"}));
    let tracks = result["tracks"].as_array().unwrap();
    assert_eq!(tracks.len(), 1);
    assert_eq!(tracks[0]["title"], "МояПесня");
}

#[test]
fn search_album_and_artist_ids_work_and_empty_cases() {
    let temp = tempfile::tempdir().unwrap();
    let index = write_file(temp.path(), "library.json", json!({
        "scope": "own", "folders": [], "items": [
            {"id": "@android/media/external/audio/media/20", "own": true,
             "title": "Track A", "artist": "Singer One", "album": "Album Alpha",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/20"},
            {"id": "@android/media/external/audio/media/21", "own": true,
             "title": "Track B", "artist": "Singer One", "album": "Album Alpha",
             "mimeType": "audio/mpeg", "uri": "content://media/external/audio/media/21"}
        ]
    }).to_string().as_bytes());

    let mut backend = Backend::start(temp.path(), None, Some(&index));
    let result = backend.call("catalog.search", json!({"query": "Singer"}));
    let artist = result["artists"].as_array().unwrap().iter().find(|artist| artist["name"] == "Singer One").unwrap().clone();
    assert_eq!(artist["id"], "Singer One");
    let artist_info = backend.call("catalog.getArtist", json!({"artistId": artist["id"]}));
    assert_eq!(artist_info["name"], "Singer One");

    let album = result["albums"].as_array().unwrap().iter().find(|album| album["title"] == "Album Alpha").unwrap().clone();
    let album_tracks = backend.call("catalog.listTracks", json!({"playlistId": album["id"]}));
    assert_eq!(album_tracks["tracks"].as_array().unwrap().len(), 2);

    let empty = backend.call("catalog.search", json!({"query": "   "}));
    assert_eq!(empty, json!({"artists": [], "albums": [], "tracks": []}));
    let nothing = backend.call("catalog.search", json!({"query": "zzzz-no-match"}));
    assert_eq!(nothing, json!({"artists": [], "albums": [], "tracks": []}));

    let err = backend.send("catalog.search", json!({}));
    assert_eq!(err["error"]["code"], -32602);
}

fn set_volumes(backend: &mut Backend, index: &Path, revision: u64, volumes: Value, items: Value) {
    let data = json!({"scope": "all", "folders": [], "items": items, "volumes": volumes});
    let mut file = tempfile::NamedTempFile::new_in(index.parent().unwrap()).unwrap();
    serde_json::to_writer(&mut file, &data).unwrap();
    file.persist(index).unwrap();
    backend.call(
        "media.setLibrary",
        json!({"path": index, "revision": revision}),
    );
}

fn volume_playlists(backend: &mut Backend) -> Vec<Value> {
    backend.call("catalog.listPlaylists", json!({}))["playlists"]
        .as_array()
        .unwrap()
        .iter()
        .filter(|list| list["id"].as_str().unwrap().starts_with("@volume/"))
        .cloned()
        .collect()
}

fn track_ids(result: &Value) -> Vec<&str> {
    result
        .as_array()
        .unwrap()
        .iter()
        .map(|track| track["id"].as_str().unwrap())
        .collect()
}

#[test]
fn volumes_keep_their_ids_and_refresh_their_files_on_remount() {
    let temp = tempfile::tempdir().unwrap();
    let first = temp.path().join("mount1");
    let second = temp.path().join("mount2");
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), None, None);
    set_volumes(&mut backend, &index, 1, json!([]), json!([]));
    assert!(volume_playlists(&mut backend).is_empty());

    let id = "@volume/usb%2Fa";
    let folder = "@volume/usb%2Fa/Artist/Album";
    let song = "@volume/usb%2Fa/Artist/Album/song.mp3";
    let mount = |path: &Path, mount: &str| json!([{"id": "usb/a", "title": "My USB", "path": path, "mount": mount}]);
    let first_song = write_file(&first, "Artist/Album/song.mp3", b"");
    write_file(&first, "gone.mp3", b"");
    set_volumes(&mut backend, &index, 2, mount(&first, "1"), json!([]));
    let lists = volume_playlists(&mut backend);
    assert_eq!(
        track_ids(&json!(lists)),
        [id, "@volume/usb%2Fa/Artist", folder]
    );
    assert_eq!(lists[0]["title"], "My USB");
    assert_eq!(lists[0]["coverIcon"], "removable");
    assert_eq!(lists[0]["trackCount"], 2);
    assert_eq!(lists[1]["parentId"], id);
    assert_eq!(lists[2]["parentId"], "@volume/usb%2Fa/Artist");
    assert_eq!(lists[2]["trackCount"], 1);
    assert_eq!(
        backend.call("playback.resolveStream", json!({"trackId": song}))["stream"]["url"],
        url::Url::from_file_path(first_song.canonicalize().unwrap())
            .unwrap()
            .as_str()
    );

    set_volumes(&mut backend, &index, 3, json!([]), json!([]));
    // The old path is still readable, as it can be during Android's EJECT.
    assert!(first_song.exists());
    assert_eq!(
        backend.send("playback.resolveStream", json!({"trackId": song}))["error"]["code"],
        1300
    );
    assert_eq!(
        backend.send("catalog.listTracks", json!({"playlistId": folder}))["error"]["code"],
        1300
    );
    assert!(volume_playlists(&mut backend).is_empty());

    let second_song = write_file(&second, "Artist/Album/song.mp3", b"");
    write_file(&second, "new.mp3", b"");
    set_volumes(&mut backend, &index, 4, mount(&second, "2"), json!([]));
    // listTracks can populate a fresh mount before the next listPlaylists.
    let result = backend.call("catalog.listTracks", json!({"playlistId": id}));
    assert_eq!(
        track_ids(&result["tracks"]),
        [song, "@volume/usb%2Fa/new.mp3"]
    );
    assert_eq!(
        backend.call("playback.resolveStream", json!({"trackId": song}))["stream"]["url"],
        url::Url::from_file_path(second_song.canonicalize().unwrap())
            .unwrap()
            .as_str()
    );

    // A quick reconnect can use the same path with a different mount token.
    fs::remove_file(second.join("new.mp3")).unwrap();
    write_file(&second, "replaced.mp3", b"");
    set_volumes(&mut backend, &index, 5, mount(&second, "3"), json!([]));
    let result = backend.call("catalog.listTracks", json!({"playlistId": id}));
    assert_eq!(
        track_ids(&result["tracks"]),
        [song, "@volume/usb%2Fa/replaced.mp3"]
    );
}

#[test]
fn volume_scan_is_cached_until_refresh_or_deletion() {
    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("drive");
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), None, None);
    let volumes =
        json!([{"id": "usb", "title": "USB", "path": root, "mount": "1", "writable": true}]);
    let params = json!({"playlistId": "@volume/usb"});
    write_file(&root, "first.mp3", b"");
    set_volumes(&mut backend, &index, 1, volumes.clone(), json!([]));
    assert_eq!(volume_playlists(&mut backend)[0]["trackCount"], 1);

    write_file(&root, "new.mp3", b"");
    set_volumes(&mut backend, &index, 2, volumes, json!([]));
    let result = backend.call("catalog.listTracks", params.clone());
    assert_eq!(track_ids(&result["tracks"]), ["@volume/usb/first.mp3"]);
    assert_eq!(volume_playlists(&mut backend)[0]["trackCount"], 2);

    write_file(&root, "another.mp3", b"");
    let deleted = backend.call(
        "catalog.deleteTracks",
        json!({"trackIds": ["@volume/usb/first.mp3"]}),
    );
    assert_eq!(deleted["deleted"], json!(["@volume/usb/first.mp3"]));
    let result = backend.call("catalog.listTracks", params);
    assert_eq!(
        track_ids(&result["tracks"]),
        ["@volume/usb/another.mp3", "@volume/usb/new.mp3"]
    );
}

#[test]
fn volume_tracks_are_unique_in_search_albums_artists_and_radio() {
    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("drive");
    let music = root.join("Music");
    let song = tagged_wav(
        &music,
        "track.wav",
        &[
            ("TIT2", "Unique Track"),
            ("TPE1", "Unique Artist"),
            ("TALB", "Unique Album"),
        ],
    );
    write_file(&root, "Elsewhere/extra.mp3", b"");
    fs::create_dir(temp.path().join("empty")).unwrap();
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), Some(&music), None);
    set_volumes(
        &mut backend,
        &index,
        1,
        json!([
            {"id": "usb", "title": "USB", "path": root, "mount": "1"},
            {"id": "empty", "title": "Empty", "path": temp.path().join("empty"), "mount": "1"}
        ]),
        json!([
            {"id": "@android/media/42", "own": true, "title": "Unique Track",
                "artist": "Unique Artist", "album": "Unique Album",
                "path": song.parent().unwrap().join("../Music/track.wav"), "uri": "content://media/42"},
            {"id": "@android/media/43", "own": true, "title": "Saved", "uri": "content://media/43"}
        ]),
    );

    let playlists = backend.call("catalog.listPlaylists", json!({}));
    assert_eq!(
        &track_ids(&playlists["playlists"])[2..],
        [
            "__root__",
            "@volume/usb",
            "@volume/usb/Elsewhere",
            "@volume/usb/Music",
            "@android/saved-media",
        ]
    );
    let result = backend.call("catalog.listTracks", json!({"playlistId": "@volume/usb"}));
    assert_eq!(
        track_ids(&result["tracks"]),
        [
            "@volume/usb/Elsewhere/extra.mp3",
            "@volume/usb/Music/track.wav"
        ]
    );
    let result = backend.call("catalog.listTracks", json!({"playlistId": "__root__"}));
    assert_eq!(track_ids(&result["tracks"]), ["track.wav"]);
    assert_eq!(result["tracks"][0]["deletable"], false);

    let result = backend.call("catalog.search", json!({"query": "Unique"}));
    assert_eq!(track_ids(&result["tracks"]), ["track.wav"]);
    assert_eq!(result["albums"][0]["trackCount"], 1);
    assert_eq!(result["albums"].as_array().unwrap().len(), 1);
    assert_eq!(track_ids(&result["artists"]), ["Unique Artist"]);
    let result = backend.call(
        "catalog.listTracks",
        json!({"playlistId": result["albums"][0]["id"]}),
    );
    assert_eq!(track_ids(&result["tracks"]), ["track.wav"]);
    let result = backend.call("catalog.getArtist", json!({"artistId": "Unique Artist"}));
    assert_eq!(result["popular"]["trackCount"], 1);
    let result = backend.call(
        "catalog.listTracks",
        json!({"playlistId": result["popular"]["id"]}),
    );
    assert_eq!(track_ids(&result["tracks"]), ["track.wav"]);
    let result = backend.call("catalog.startRadio", json!({"seed": "__wave__"}));
    let ids: HashSet<_> = track_ids(&result["initialTracks"]).into_iter().collect();
    assert_eq!(
        ids,
        HashSet::from([
            "track.wav",
            "@volume/usb/Elsewhere/extra.mp3",
            "@android/media/43"
        ])
    );

    let result = backend.call("catalog.deleteTracks", json!({"trackIds": ["track.wav"]}));
    assert_eq!(result["failed"][0]["trackId"], "track.wav");
    assert!(song.exists());

    // A host update must also stop an overlapping musicDir from opening an ejected volume.
    set_volumes(&mut backend, &index, 2, json!([]), json!([]));
    assert_eq!(
        backend.send("playback.resolveStream", json!({"trackId": "track.wav"}))["error"]["code"],
        1300
    );
    assert_eq!(
        backend.send("catalog.listTracks", json!({"playlistId": "__root__"}))["error"]["code"],
        1300
    );
}

#[test]
fn only_writable_volume_folders_and_tracks_can_be_deleted() {
    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("drive");
    let song = write_file(&root, "Album/song.mp3", b"");
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), None, None);
    let mut volume = json!({"id": "usb", "title": "USB", "path": root, "mount": "1"});
    let folder = "@volume/usb/Album";
    let id = "@volume/usb/Album/song.mp3";
    let folder_params = json!({"playlistId": folder});
    let track_params = json!({"trackIds": [id]});

    set_volumes(&mut backend, &index, 1, json!([volume]), json!([]));
    let lists = volume_playlists(&mut backend);
    assert_ne!(lists[0]["deletable"], true);
    assert_ne!(lists[1]["deletable"], true);
    assert_eq!(
        backend.call("catalog.listTracks", folder_params.clone())["tracks"][0]["deletable"],
        false
    );
    assert_eq!(
        backend.call("catalog.deleteTracks", track_params.clone())["failed"][0]["trackId"],
        id
    );
    assert_eq!(
        backend.send("catalog.deletePlaylist", folder_params.clone())["error"]["code"],
        1300
    );
    assert!(song.exists());

    volume["writable"] = json!(true);
    set_volumes(&mut backend, &index, 2, json!([volume]), json!([]));
    assert_eq!(
        backend.call("catalog.listTracks", folder_params.clone())["tracks"][0]["deletable"],
        true
    );
    let lists = volume_playlists(&mut backend);
    assert_ne!(lists[0]["deletable"], true);
    assert_eq!(lists[1]["deletable"], true);
    assert_eq!(
        backend.send(
            "catalog.deletePlaylist",
            json!({"playlistId": "@volume/usb"})
        )["error"]["code"],
        1300
    );
    assert_eq!(
        backend.call("catalog.deletePlaylist", folder_params)["deleted"],
        json!([id])
    );
    assert!(!song.exists());
    assert!(root.exists());
    assert!(volume_playlists(&mut backend).is_empty());
}

#[cfg(unix)]
#[test]
fn volume_paths_cannot_leave_the_mount_or_follow_directory_links_in_a_scan() {
    use std::os::unix::fs::symlink;

    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("drive");
    let outside = write_file(temp.path(), "outside/song.mp3", b"");
    let inside = write_file(&root, "Album/song.mp3", b"");
    symlink(&outside, root.join("outside.mp3")).unwrap();
    symlink(outside.parent().unwrap(), root.join("outside-dir")).unwrap();
    symlink(inside.parent().unwrap(), root.join("inside-dir")).unwrap();
    symlink(&inside, root.join("inside.mp3")).unwrap();
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), None, None);
    set_volumes(
        &mut backend,
        &index,
        1,
        json!([
            {"id": "usb/a", "title": "USB", "path": root, "mount": "1", "writable": true},
            {"id": "usb%2Fa", "title": "Another", "path": outside.parent().unwrap(), "mount": "2"}
        ]),
        json!([]),
    );

    assert_eq!(
        track_ids(&json!(volume_playlists(&mut backend))),
        [
            "@volume/usb%252Fa",
            "@volume/usb%2Fa",
            "@volume/usb%2Fa/Album"
        ]
    );
    for path in [
        "../outside/song.mp3",
        "/etc/song.mp3",
        "outside.mp3",
        "outside-dir/song.mp3",
    ] {
        let id = format!("@volume/usb%2Fa/{path}");
        assert_eq!(
            backend.send("playback.resolveStream", json!({"trackId": id}))["error"]["code"],
            1300,
            "{path}"
        );
    }
    assert_eq!(
        backend.call(
            "playback.resolveStream",
            json!({"trackId": "@volume/usb%2Fa/inside.mp3"})
        )["stream"]["url"],
        url::Url::from_file_path(inside.canonicalize().unwrap())
            .unwrap()
            .as_str()
    );

    // Swapping a cached file for an outside symlink cannot delete through it.
    fs::remove_file(root.join("inside.mp3")).unwrap();
    symlink(&outside, root.join("inside.mp3")).unwrap();
    let result = backend.call(
        "catalog.deleteTracks",
        json!({"trackIds": ["@volume/usb%2Fa/inside.mp3"]}),
    );
    assert_eq!(result["deleted"], json!([]));
    assert!(outside.exists());
}

#[test]
fn volume_track_covers_are_recreated_if_the_cached_file_disappears() {
    use id3::frame::{Picture, PictureType};
    use id3::TagLike;

    let temp = tempfile::tempdir().unwrap();
    let root = temp.path().join("drive");
    let file = tagged_wav(&root, "song.wav", &[("TIT2", "With a cover")]);
    let mut tag = id3::Tag::read_from_path(&file).unwrap();
    tag.add_frame(Picture {
        mime_type: "image/png".into(),
        picture_type: PictureType::CoverFront,
        description: String::new(),
        data: b"\x89PNG\r\n\x1a\n".to_vec(),
    });
    tag.write_to_path(&file, id3::Version::Id3v24).unwrap();
    let index = temp.path().join("library.json");
    let mut backend = Backend::start(temp.path(), None, None);
    set_volumes(
        &mut backend,
        &index,
        1,
        json!([
            {"id": "usb", "title": "USB", "path": root, "mount": "1"}
        ]),
        json!([]),
    );
    backend.call("catalog.search", json!({"query": "With a cover"}));
    let list = json!({"playlistId": "@volume/usb"});
    let result = backend.call("catalog.listTracks", list.clone());
    let cover_url = result["tracks"][0]["coverUrl"].as_str().unwrap();
    let cover = url::Url::parse(cover_url).unwrap().to_file_path().unwrap();
    assert!(cover.is_file());
    fs::remove_file(&cover).unwrap();
    let result = backend.call("catalog.listTracks", list);
    assert_eq!(result["tracks"][0]["title"], "With a cover");
    assert_eq!(result["tracks"][0]["coverUrl"], cover_url);
    assert!(cover.is_file());
}
