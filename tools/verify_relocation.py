"""Portable archive acceptance with public test inputs in an isolated, disposable workspace."""
import hashlib, json, os, sqlite3, stat, subprocess
from contextlib import closing
from pathlib import Path


def _digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(512 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def _snapshot(app):
    data = app / "Data"
    with closing(sqlite3.connect((data / "voxkey.db").as_uri()+"?mode=ro", uri=True)) as db:
        assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        assert list(db.execute("PRAGMA foreign_key_check")) == []
        settings = list(db.execute("SELECT key,value FROM settings ORDER BY key"))
        history = list(db.execute("SELECT id,created_ms,text,audio,model,favorite,is_file FROM history ORDER BY id"))
        detail = list(db.execute("SELECT * FROM history_details ORDER BY history_id"))
        assert db.execute("PRAGMA user_version").fetchone() == (3,)
    assert len(history) == len(detail) == 2
    audio = {}
    for _, _, text, leaf, model, _, is_file in history:
        assert text and model and is_file and leaf == Path(leaf).name and leaf
        p = data / "recordings" / "managed" / leaf
        assert p.is_file() and p.stat().st_size > 44
        audio[leaf] = _digest(p)
    models = {p.name:_digest(p) for p in (data / "models").iterdir() if p.is_file()}
    return settings, history, detail, audio, models


def verify(app, cwd, profile, env, model_id, model_name, expected_hash):
    before = _snapshot(app)
    assert dict(before[0]).get("selected_model") == json.dumps([model_id],separators=(",",":"))
    assert before[4][model_name] == expected_hash
    # A real same-volume move with the app and its SQLite connection closed.
    # Deliberately remove the old absolute name by renaming rather than copying.
    moved = app.parent / "再次移动 中文 Portable"
    app.rename(moved)
    assert moved.is_dir() and not app.exists()
    def list_models():
        return subprocess.run([str(moved/"VoxKey.exe"), "--list-models", "--json"], cwd=cwd,
                              env=env, stdin=subprocess.DEVNULL, capture_output=True, timeout=60)
    positive = list_models()
    assert positive.returncode == 0, positive.stderr.decode("utf-8","replace")[:300]
    result = json.loads(positive.stdout)
    assert any(x["id"]==model_id and x["active"] and x["installed"] for x in result)
    after = _snapshot(moved)
    assert before == after, "Settings/history/model or referenced audio did not survive relocation"
    assert not any((moved/"Data"/("voxkey.db"+s)).exists() for s in ("-wal","-shm","-journal"))
    db = moved/"Data"/"voxkey.db"
    checksum = _digest(db); perms = db.stat().st_mode
    # FILE_ATTRIBUTE_READONLY on the disposable DB; no ACL changes.
    try:
        os.chmod(db, stat.S_IREAD)
        assert db.stat().st_file_attributes & stat.FILE_ATTRIBUTE_READONLY
        failed = list_models()
        error = json.loads(failed.stderr.decode("utf-8").strip().splitlines()[-1]).get("error","")
        assert failed.returncode != 0 and not failed.stdout.strip() and "voxkey.db" in error, (failed.returncode,error[:240])
        assert _digest(db) == checksum and not app.exists()
    finally:
        os.chmod(db, perms | stat.S_IWRITE)
    for root in (cwd,profile):
        assert not any(p.is_file() for p in root.rglob("*")), f"Unexpected external profile/cwd file: {root.name}"
    return {"same_volume_real_rename":True, "old_absolute_location_absent":True,
            "subprocess_paths_isolated":True, "sqlite_quick_reopen_integrity":"ok",
            "settings_count":len(after[0]),"history_rows":len(after[1]),"details_rows":len(after[2]),
            "managed_wav_count":len(after[3]),"verified_model_files":len(after[4]),
            "restored_selected_model":model_id, "readonly_db_controlled_failure_code":failed.returncode,
            "readonly_db_sha256_unchanged":True,"profile_or_cwd_fallback_files":0}
