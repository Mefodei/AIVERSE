-- Online schema 3. Only leased remote lockstep matches have a restart record.
CREATE TABLE online_recovery (
    match_id TEXT PRIMARY KEY REFERENCES matches(id) ON DELETE CASCADE,
    allocation TEXT NOT NULL,
    game TEXT NOT NULL,
    previous_control TEXT NOT NULL,
    previous_server TEXT NOT NULL,
    region TEXT,
    fence_ms INTEGER NOT NULL,
    deadline_ms INTEGER,
    checkpoint TEXT,
    captured_ms INTEGER
);
CREATE TRIGGER online_recovery_finished AFTER UPDATE OF state ON matches
WHEN NEW.state NOT IN ('running','recovering')
BEGIN
    DELETE FROM online_recovery WHERE match_id=NEW.id;
END;
