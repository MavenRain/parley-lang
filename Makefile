# Builds parley-lang with TinyCC. See README.md.
TCC ?= tcc
CC ?= cc
CFLAGS = -std=c99 -Wall -Werror -Isrc
CLANG_FLAGS = -std=c99 -Wall -Wextra -Wswitch-enum -Werror -fsyntax-only -Isrc
FRONT = src/front/base.c src/front/lexer.c src/front/parser.c src/front/front.c src/front/eval.c src/front/check.c src/front/entry.c src/front/lower.c
FRONT += src/front/text.c src/front/data.c src/front/decode.c src/front/task.c src/front/mock.c
TARGET = src/verify.c src/interpret.c src/wasm.c src/scan.c
SAFETY_TOOL = test/safetytool.c src/front/base.c src/front/text.c $(TARGET) src/flow_verify.c
DB = src/db/db.c src/db/tree.c src/db/graph.c src/db/replay.c src/db/store.c \
     src/db/query.c src/db/export.c src/db/driver.c src/db/integrity.c src/db/help.c
FLOW = src/flow.c src/flow_verify.c src/flow_manifest.c
MCP_PROTO = src/mcp_proto.c src/front/json.c
SRC = src/main.c src/bundle.c src/check_json.c src/fmt.c src/mcp.c $(MCP_PROTO) $(FRONT) $(TARGET) $(DB) $(FLOW)
SRC += src/serve.c src/serve_http.c
SERVE_TOOL = test/servetool.c src/front/json.c src/front/base.c src/front/text.c
KERNEL = $(filter-out src/front/front.c src/front/lower.c src/front/entry.c,$(FRONT))
FRONT_TOOL = test/fronttool.c $(KERNEL)
PATH_TOOL = test/pathtool.c $(KERNEL)
GATE = test/gate.c $(KERNEL) src/front/front.c src/front/entry.c src/verify.c src/interpret.c build/domain.c
TASK_TOOL = test/tasktool.c $(filter-out test/gate.c,$(GATE))
S6_TOOL = test/s6tool.c $(filter-out test/gate.c,$(GATE))
FLOW_SCAN = test/flowscan.c $(filter-out test/gate.c,$(GATE)) $(FLOW) src/wasm.c src/scan.c
HEADERS = $(wildcard src/*.h src/front/*.h src/db/*.h)

NODE = /opt/homebrew/bin/node
DENO = /opt/homebrew/bin/deno
WAT2WASM = /opt/homebrew/bin/wat2wasm
SQLITE = sqlite-amalgamation-3540100
SQLITE_DIR = build/probe/$(SQLITE)
SQLITE_C = $(SQLITE_DIR)/sqlite3.c
SQLITE_H = $(SQLITE_DIR)/sqlite3.h
SQLITE_FLAGS = -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0 -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_DISABLE_INTRINSIC
OPENSSL ?= /opt/homebrew/opt/openssl
DB_INCLUDES = -I$(SQLITE_DIR) -I$(OPENSSL)/include
DB_LIBS = build/probe/sqlite3.o -L$(OPENSSL)/lib -lcrypto
STORAGE = $(FRONT) src/verify.c src/interpret.c $(DB) $(FLOW)
DB_FAIL = test/dbfail.c $(STORAGE)

.PHONY: build check check-clang check-clang-sqlite check-clang-db clean probes probe-jspi probe-sqlite verify-sqlite probe-hash
.DELETE_ON_ERROR:

build: build/langc build/fronttool build/pathtool build/safetytool

build/domain.c: domain/domain.lang gen/embed.c
	mkdir -p build
	$(TCC) -run gen/embed.c domain/domain.lang build/domain.c

build/launcher.c: runtime/runner.mjs gen/embed.c
	mkdir -p build
	$(TCC) -run gen/embed.c runtime/runner.mjs build/launcher.c launcher

build/langc: $(SRC) $(HEADERS) build/domain.c build/launcher.c build/probe/sqlite3.o $(SQLITE_H)
	$(TCC) $(CFLAGS) $(DB_INCLUDES) -o $@ $(SRC) build/domain.c build/launcher.c $(DB_LIBS)

build/fronttool: $(FRONT_TOOL) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o build/fronttool $(FRONT_TOOL)

build/pathtool: $(PATH_TOOL) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(PATH_TOOL)

build/safetytool: $(SAFETY_TOOL) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(SAFETY_TOOL)

build/gate: $(GATE) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(GATE)

build/tasktool: $(TASK_TOOL) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(TASK_TOOL)

build/flowscan: $(FLOW_SCAN) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(FLOW_SCAN)

build/s6tool: $(S6_TOOL) $(HEADERS)
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ $(S6_TOOL)

.PHONY: check-providers
S7_DENO = env DENO_NO_UPDATE_CHECK=1 $(DENO) run --no-config --no-lock --no-remote --cached-only --no-prompt
S7_NODE = $(NODE) --experimental-wasm-jspi --unhandled-rejections=strict
check-providers: build/langc
	$(S7_NODE) test/s7/adapters.mjs
	$(S7_DENO) test/s7/adapters.mjs
	$(S7_NODE) test/s7/host.mjs
	$(S7_DENO) test/s7/host.mjs
	$(S7_NODE) test/s7/pi-wire.mjs
	$(S7_DENO) test/s7/pi-wire.mjs
	$(S7_NODE) test/s7/workflow.mjs
	$(S7_DENO) --allow-env=NODE_V8_COVERAGE --allow-sys=uid --allow-read=build --allow-write=build --allow-run=build/langc,$(DENO),/bin/ln test/s7/workflow.mjs
	$(S7_NODE) test/s8/workflow.mjs
	$(S7_DENO) --allow-env=NODE_V8_COVERAGE --allow-read=build,test/s8 --allow-write=build --allow-run=build/langc,$(DENO) test/s8/workflow.mjs
	$(S7_NODE) test/s8/transport.mjs
	$(S7_DENO) test/s8/transport.mjs

.PHONY: check-ports
check-ports: build/langc build/agenttool
	build/agenttool ports
	$(S7_NODE) test/s10/workflow.mjs
	$(S7_DENO) --allow-env=NODE_V8_COVERAGE --allow-read=build,test/s10 --allow-write=build --allow-run=build/langc,$(DENO) test/s10/workflow.mjs

.PHONY: check-workflow
check-workflow: build/langc build/s6tool build/flowscan
	build/flowscan
	env DENO_NO_UPDATE_CHECK=1 build/s6tool

# Link the SQLite object first. TinyCC on Darwin can otherwise report
# overlapping GOT bindings for the POSIX calls shared with the driver.
build/dbtool: test/dbtool.c build/probe/sqlite3.o $(SQLITE_H)
	$(TCC) $(CFLAGS) -I$(SQLITE_DIR) -o $@ build/probe/sqlite3.o test/dbtool.c

build/mcptool: test/mcptool.c
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ test/mcptool.c

build/agenttool: test/agenttool.c build/probe/sqlite3.o $(SQLITE_H)
	$(CC) $(CLANG_FLAGS) -I$(SQLITE_DIR) test/agenttool.c
	$(TCC) $(CFLAGS) -I$(SQLITE_DIR) -o $@ build/probe/sqlite3.o test/agenttool.c

build/servetool: $(SERVE_TOOL) test/s11/vectors.h $(HEADERS) build/probe/sqlite3.o $(SQLITE_H)
	$(CC) $(CLANG_FLAGS) $(DB_INCLUDES) $(SERVE_TOOL)
	$(TCC) $(CFLAGS) $(DB_INCLUDES) -o $@ $(SERVE_TOOL) $(DB_LIBS)

.PHONY: check-service
check-service: build/langc build/servetool
	build/servetool

build/measure: probe/measure.c Makefile
	mkdir -p build
	$(CC) $(CLANG_FLAGS) $<
	$(TCC) $(CFLAGS) -o $@ $<

build/measuretool: test/measuretool.c Makefile
	mkdir -p build
	$(CC) $(CLANG_FLAGS) $<
	$(TCC) $(CFLAGS) -o $@ $<

.PHONY: check-measure
check-measure: build/langc build/measure build/measuretool
	build/langc fmt --check test/s12/counts.lang
	build/measuretool

FMT_TOOL = test/fmttool.c src/fmt.c src/front/base.c src/front/lexer.c src/front/parser.c \
           src/front/text.c src/front/json.c src/front/front.c build/domain.c
build/fmttool: $(FMT_TOOL) $(HEADERS)
	$(CC) $(CLANG_FLAGS) $(FMT_TOOL)
	$(TCC) $(CFLAGS) -o $@ $(FMT_TOOL)

.PHONY: check-agents
check-agents: build/langc build/agenttool build/fmttool
	build/fmttool
	env DENO_NO_UPDATE_CHECK=1 build/agenttool

build/mcpbounds: test/mcpbounds.c $(MCP_PROTO) src/mcp_proto.h src/front/json.h
	mkdir -p build
	$(TCC) $(CFLAGS) -o $@ test/mcpbounds.c $(MCP_PROTO)

build/dbfail: $(DB_FAIL) $(HEADERS) build/domain.c build/probe/sqlite3.o $(SQLITE_H)
	$(TCC) $(CFLAGS) -DPARLEY_DB_TEST $(DB_INCLUDES) -o $@ $(DB_FAIL) build/domain.c $(DB_LIBS)

check-clang-db: test/dbtool.c $(DB_FAIL) $(HEADERS) $(SQLITE_H)
	$(CC) $(CLANG_FLAGS) -I$(SQLITE_DIR) test/dbtool.c
	$(CC) $(CLANG_FLAGS) -DPARLEY_DB_TEST $(DB_INCLUDES) $(DB_FAIL)

.PHONY: check-db
check-db: check-clang-db build/langc build/dbtool build/dbfail
	build/dbtool
	build/dbtool s8

.PHONY: probe-db
probe-db: build/probe/db-speed
	build/probe/db-speed

build/probe/db-speed: probe/db-speed.c $(STORAGE) $(HEADERS) build/domain.c build/probe/sqlite3.o $(SQLITE_H)
	$(CC) $(CLANG_FLAGS) $(DB_INCLUDES) probe/db-speed.c
	$(TCC) $(CFLAGS) $(DB_INCLUDES) -o $@ build/probe/sqlite3.o probe/db-speed.c $(STORAGE) build/domain.c -L$(OPENSSL)/lib -lcrypto

check-clang: build/domain.c build/launcher.c check-clang-sqlite check-clang-db
	$(CC) $(CLANG_FLAGS) $(DB_INCLUDES) $(SRC) build/domain.c build/launcher.c
	$(CC) $(CLANG_FLAGS) gen/embed.c
	$(CC) $(CLANG_FLAGS) $(FRONT_TOOL)
	$(CC) $(CLANG_FLAGS) $(PATH_TOOL)
	$(CC) $(CLANG_FLAGS) $(SAFETY_TOOL)
	$(CC) $(CLANG_FLAGS) test/gate.c test/tasktool.c test/s6tool.c test/flowscan.c test/mcptool.c test/mcpbounds.c

build/probe/jspi.wasm: probe/jspi.wat
	mkdir -p build/probe
	$(WAT2WASM) $< -o $@

probe-jspi: build/probe/jspi.wasm
	$(NODE) probe/jspi.mjs $< NoJspi
	$(NODE) --experimental-wasm-jspi probe/jspi.mjs $< Resumed
	env DENO_NO_UPDATE_CHECK=1 $(DENO) run --no-config --no-lock --no-remote --cached-only --no-prompt --allow-read=$< probe/jspi.mjs $< Resumed

verify-sqlite: vendor/$(SQLITE).zip vendor/SHA256SUMS
	@found=0; while read -r sum file || [ -n "$$sum" ]; do case "$$sum" in ''|'#'*|*[!0-9a-fA-F]*) continue ;; esac; [ "$${#sum}" -eq 64 ] || continue; case "$$file" in "$<"|"*$<") found=1 ;; esac; done < vendor/SHA256SUMS; [ "$$found" -eq 1 ] || { echo "verify-sqlite: $< not in vendor/SHA256SUMS" >&2; exit 1; }
	shasum -a 256 --strict -c vendor/SHA256SUMS

# Extract source under build only after checking the offline archive.
$(SQLITE_C) $(SQLITE_H): vendor/$(SQLITE).zip vendor/SHA256SUMS Makefile | verify-sqlite
	mkdir -p $(SQLITE_DIR)
	unzip -p $< $(SQLITE)/$(notdir $@) > $@.tmp && mv $@.tmp $@ || { rm -f $@.tmp; exit 1; }

build/probe/sqlite3.o: $(SQLITE_C) $(SQLITE_H) Makefile
	$(TCC) $(SQLITE_FLAGS) -c -o $@ $<

check-clang-sqlite: probe/sqlite-probe.c $(SQLITE_H)
	$(CC) $(CLANG_FLAGS) -I$(SQLITE_DIR) $<

build/probe/sqlite-probe: probe/sqlite-probe.c build/probe/sqlite3.o $(SQLITE_H)
	$(TCC) $(CFLAGS) -I$(SQLITE_DIR) -o $@ probe/sqlite-probe.c build/probe/sqlite3.o

probe-sqlite: verify-sqlite check-clang-sqlite build/probe/sqlite-probe
	build/probe/sqlite-probe

# Only an experiment. Timings vary with the machine and load.
probe-hash: probe/hash-speed.c
	mkdir -p build/probe
	$(CC) $(CLANG_FLAGS) -I$(OPENSSL)/include $<
	$(TCC) $(CFLAGS) -I$(OPENSSL)/include -L$(OPENSSL)/lib -o build/probe/hash-speed $< -lcrypto
	build/probe/hash-speed

probes: probe-jspi probe-sqlite

# Optional. The offline compiler gate has no tokenizer dependency.
PYTHON_CONFIG ?= python3.14-config
build/toktool: probe/tokens.c
	mkdir -p build
	$(CC) -std=c99 -Wall -Wextra -Werror $(shell $(PYTHON_CONFIG) --includes) -o $@ $< $(shell $(PYTHON_CONFIG) --embed --ldflags)

.PHONY: token-count
token-count: build/toktool
	build/toktool "$(RANKS)"

check: build build/gate build/tasktool build/s6tool build/flowscan build/mcptool build/mcpbounds check-clang probes check-db check-providers check-agents check-ports check-service check-measure
	build/mcpbounds
	build/mcptool
	build/fronttool
	build/pathtool
	build/tasktool
	build/flowscan
	env DENO_NO_UPDATE_CHECK=1 build/gate
	env DENO_NO_UPDATE_CHECK=1 build/s6tool

clean:
	rm -rf build
