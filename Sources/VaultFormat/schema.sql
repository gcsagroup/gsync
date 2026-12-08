-- 统一保险库 v2。创建方在同一事务内初始化结构，验证文件身份后才交给用户。
PRAGMA application_id=0x50425332;
PRAGMA user_version=2;
CREATE TABLE vault_info(singleton INTEGER PRIMARY KEY CHECK(singleton=1), identity TEXT NOT NULL, name TEXT NOT NULL,
    generation INTEGER NOT NULL DEFAULT 0);
CREATE TABLE versions(revision TEXT PRIMARY KEY, item TEXT NOT NULL, body BLOB NOT NULL) WITHOUT ROWID;
CREATE INDEX item_history ON versions(item);
CREATE TABLE items(id TEXT PRIMARY KEY, revision TEXT NOT NULL REFERENCES versions(revision),
    bookmarks INTEGER NOT NULL, kind TEXT NOT NULL, parent TEXT NOT NULL, position INTEGER NOT NULL,
    deleted INTEGER NOT NULL, title TEXT NOT NULL, url TEXT NOT NULL, username TEXT NOT NULL, origin TEXT NOT NULL DEFAULT '') WITHOUT ROWID;
CREATE INDEX children ON items(bookmarks,deleted,parent,position,id);
CREATE INDEX sites ON items(bookmarks,deleted,origin,id);
CREATE INDEX item_order ON items(bookmarks,position);
