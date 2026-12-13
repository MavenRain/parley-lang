/* S1 storage test. Adapt the checks in errand-lang 8de8edd for 48-byte
 * keys. Test bytes stand in for Core, types and hashes. No user path. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sqlite3.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "sqlite probe failed on line %d: %s\n", __LINE__, #expr); \
    goto cleanup; \
} } while (0)

static int run(sqlite3 *db, const char *sql, int expected) {
    int rc = sqlite3_exec(db, sql, NULL, NULL, NULL);
    if (rc != expected) {
        fprintf(stderr, "%s: expected %d, got %d (%s)\n",
                sql, expected, rc, sqlite3_errmsg(db));
        return 0;
    }
    return 1;
}

/* The join must return exactly one row and every byte must agree.
 * The count detects a definition left behind by a failed change. */
static int snapshot(sqlite3 *db, int count, int key, int value) {
    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT (SELECT count(*) FROM def), d.hash, d.core, d.ty "
        "FROM name n JOIN def d ON d.hash=n.hash WHERE n.label='test'";
    unsigned char bytes[48];
    const void *got;
    int ok = 0;
    memset(bytes, key, sizeof bytes);
    if (sqlite3_prepare_v2(db, sql, -1, &q, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) == count &&
        sqlite3_column_type(q, 1) == SQLITE_BLOB &&
        (got = sqlite3_column_blob(q, 1)) != NULL &&
        sqlite3_column_bytes(q, 1) == (int)sizeof bytes &&
        memcmp(got, bytes, sizeof bytes) == 0 &&
        sqlite3_column_type(q, 2) == SQLITE_BLOB &&
        (got = sqlite3_column_blob(q, 2)) != NULL &&
        sqlite3_column_bytes(q, 2) == 1 && *(const unsigned char *)got == value &&
        sqlite3_column_type(q, 3) == SQLITE_BLOB &&
        (got = sqlite3_column_blob(q, 3)) != NULL &&
        sqlite3_column_bytes(q, 3) == 3 && memcmp(got, "Nat", 3) == 0 &&
        sqlite3_step(q) == SQLITE_DONE) ok = 1;
    return sqlite3_finalize(q) == SQLITE_OK && ok;
}

int main(int argc, char **argv) {
    char dir[] = "build/probe/s1.XXXXXX";
    char path[128], journal[128], missing[128];
    sqlite3 *db = NULL, *reader = NULL, *bad = NULL;
    const int rw = SQLITE_OPEN_READWRITE;
    int failed = 1;
    (void)argv;
    if (argc != 1) return 2;
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    snprintf(path, sizeof path, "%s/parley.db", dir);
    snprintf(journal, sizeof journal, "%s/parley.db-journal", dir);
    snprintf(missing, sizeof missing, "%s/missing/parley.db", dir);
    CHECK(SQLITE_VERSION_NUMBER == 3054001);
    CHECK(sqlite3_libversion_number() == SQLITE_VERSION_NUMBER);
    CHECK(strcmp(sqlite3_sourceid(), SQLITE_SOURCE_ID) == 0);
    CHECK(sqlite3_threadsafe() == 0);
    CHECK(sqlite3_compileoption_used("OMIT_LOAD_EXTENSION"));
    CHECK(sqlite3_compileoption_used("DQS=0"));
    CHECK(sqlite3_compileoption_used("DEFAULT_MEMSTATUS=0"));
    printf("SQLite %s %s\n", sqlite3_libversion(), path);
    CHECK(sqlite3_open_v2(path, &db, rw | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK);
    CHECK(run(db, "PRAGMA foreign_keys=ON", SQLITE_OK));
    CHECK(run(db, "BEGIN IMMEDIATE", SQLITE_OK));
    CHECK(run(db, "CREATE TABLE def(hash BLOB PRIMARY KEY "
              "CHECK(typeof(hash)='blob' AND length(hash)=48),"
              "core BLOB NOT NULL, ty BLOB NOT NULL) WITHOUT ROWID", SQLITE_OK));
    CHECK(run(db, "CREATE TABLE name(label TEXT PRIMARY KEY,"
              "hash BLOB NOT NULL REFERENCES def(hash)) WITHOUT ROWID", SQLITE_OK));
    CHECK(run(db, "INSERT INTO def VALUES(zeroblob(48),x'2a',x'4e6174')", SQLITE_OK));
    CHECK(run(db, "INSERT INTO name VALUES('test',zeroblob(48))", SQLITE_OK));
    CHECK(run(db, "COMMIT", SQLITE_OK));
    CHECK(sqlite3_close(db) == SQLITE_OK);
    db = NULL;

    CHECK(sqlite3_open_v2(path, &db, rw, NULL) == SQLITE_OK);
    CHECK(run(db, "PRAGMA foreign_keys=ON", SQLITE_OK));
    CHECK(snapshot(db, 1, 0, 42));
    puts("commit close reopen key=48 core=42 type=Nat rows=1");
    CHECK(sqlite3_open_v2(path, &reader, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK);
    CHECK(run(db, "BEGIN IMMEDIATE", SQLITE_OK));
    CHECK(run(db, "INSERT INTO def VALUES(CAST(printf('%048d',0) AS BLOB),"
              "x'2b',x'4e6174')", SQLITE_OK));
    CHECK(run(db, "UPDATE name SET hash=CAST(printf('%048d',0) AS BLOB)", SQLITE_OK));
    CHECK(snapshot(db, 2, '0', 43));
    CHECK(snapshot(reader, 1, 0, 42));
    CHECK(run(db, "INSERT INTO def VALUES(zeroblob(47),x'',x'')", SQLITE_CONSTRAINT));
    CHECK(sqlite3_extended_errcode(db) == SQLITE_CONSTRAINT_CHECK);
    CHECK(run(db, "INSERT INTO def VALUES(printf('%048d',1),x'',x'')", SQLITE_CONSTRAINT));
    CHECK(sqlite3_extended_errcode(db) == SQLITE_CONSTRAINT_CHECK);
    CHECK(run(db, "DELETE FROM def WHERE core=x'2b'", SQLITE_CONSTRAINT));
    CHECK(sqlite3_extended_errcode(db) == SQLITE_CONSTRAINT_FOREIGNKEY);
    CHECK(run(db, "ROLLBACK", SQLITE_OK));
    CHECK(snapshot(db, 1, 0, 42));
    CHECK(sqlite3_close(reader) == SQLITE_OK);
    reader = NULL;
    CHECK(sqlite3_close(db) == SQLITE_OK);
    db = NULL;
    CHECK(sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK);
    CHECK(snapshot(db, 1, 0, 42));
    puts("writer=43 reader=42 short/text/foreign-key refused rollback reopen=42 rows=1");
    CHECK(sqlite3_open_v2(missing, &bad, rw | SQLITE_OPEN_CREATE, NULL) == SQLITE_CANTOPEN);
    printf("missing parent SQLITE_CANTOPEN=%d\n", SQLITE_CANTOPEN);
    failed = 0;

cleanup:
    if (bad && sqlite3_close(bad) != SQLITE_OK) failed = 1;
    if (reader && sqlite3_close(reader) != SQLITE_OK) failed = 1;
    if (db && sqlite3_close(db) != SQLITE_OK) failed = 1;
    if (unlink(journal) && errno != ENOENT) { perror("unlink"); failed = 1; }
    if (unlink(path) && (errno != ENOENT || !failed)) { perror("unlink"); failed = 1; }
    if (rmdir(dir)) { perror("rmdir"); failed = 1; }
    if (!failed) puts("PROBE OK sqlite");
    return failed;
}
