/* Export and import copy an open read snapshot to a closed new file.
   No text or uncommitted pages are part of the interchange format. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include "db/internal.h"

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

static int copy_pages(Store *s, const char *temp) {
  sqlite3 *dst = NULL;
  sqlite3_backup *copy = NULL;
  int fk = 0;
  int rc = sqlite3_open_v2(temp, &dst, SQLITE_OPEN_READWRITE, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_exec(dst, "PRAGMA foreign_keys=ON", NULL, NULL, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_db_config(dst, SQLITE_DBCONFIG_ENABLE_FKEY, -1, &fk);
  if (rc == SQLITE_OK && !fk) rc = SQLITE_CONSTRAINT;
  if (rc == SQLITE_OK) {
    copy = sqlite3_backup_init(dst, "main", s->db, "main");
    if (!copy) rc = sqlite3_errcode(dst);
  }
  if (copy) {
    rc = sqlite3_backup_step(copy, -1);
    int end = sqlite3_backup_finish(copy);
    if (rc == SQLITE_DONE) rc = end;
  }
  if (rc == SQLITE_OK) rc = sqlite3_exec(dst, "PRAGMA journal_mode=DELETE", NULL, NULL, NULL);
  int closed = sqlite3_close(dst);
  return sql_error(s, rc, "copy snapshot") && sql_error(s, closed, "close snapshot");
}

int snapshot(Store *s, const char *dest) {
  s->subject = dest;
  if (!dest[0] || !strcmp(dest, ":memory:"))
    return db_error(s, "DB_OPEN", "expected a file path");
  if (!read_graph(s, "snapshot", "", 0)) return 0;
  s->subject = dest;
  size_t size = strlen(dest) + 16;
  char *temp = db_alloc(s, size);
  if (!temp) return 0;
  snprintf(temp, size, "%s.tmp.XXXXXX", dest);
  int fd = mkstemp(temp);
  if (fd < 0) return db_error(s, errno == ENOSPC ? "DB_FULL" : "DB_OPEN",
                              "cannot create snapshot");
  int ok = close(fd) == 0 && copy_pages(s, temp) && db_test(s, "copied", NULL) &&
           sql_exec(s, "COMMIT", "finish snapshot read") && db_close(s);
  /* Both connections are now closed. A hard link is an atomic create
     in this directory and preserves any existing destination. */
  if (ok && link(temp, dest) != 0) {
    ok = db_error(s, errno == EEXIST ? "DB_CONFLICT" : errno == ENOSPC ? "DB_FULL" : "DB_IO",
                  "cannot publish a new snapshot");
  }
  if (unlink(temp) || !ok) return db_error(s, "DB_IO", "snapshot failed");
  return 1;
}
