// Host unit tests for src/os/file_types.c: the per-type choices, first sight,
// resolution and the /system/file-types.json store (over the SD fake).
#include "check.h"
#include "file_types.h"
#include "fakes/sdcard_fake.h"
#include "umm_malloc.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void umm_fake_fail(bool fail);

static const ft_handler_t ED = {"net.picodeck.editor", "Editor", "txt lua"};
static const ft_handler_t RS = {FT_RUN_SCRIPT_ID, FT_RUN_SCRIPT_NAME, "lua"};
static const ft_handler_t MP = {"net.picodeck.mediaplayer", "Media Player", "mp3 jpg"};
static const ft_handler_t TD = {"com.x.tapedeck", "Tape Deck", "mp3"};
static const ft_handler_t NEWAPP = {"org.y.player", "Player", "mp3"};
static const ft_handler_t BASIC = {"org.y.basic", "Basic", "lua bas"};

static ft_store_t *fresh(void) {
  sdfake_reset();
  umm_fake_fail(false);
  ft_store_t *s = ft_store_new();
  CHECK(s != NULL);
  return s;
}

static void test_case1_no_handler(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP};
  ft_resolution_t r;
  ft_resolve(s, h, 1, "zz", false, &r);
  CHECK(r.verdict == FT_NONE);
  ft_resolve(s, h, 1, "zz", true, &r);
  CHECK(r.verdict == FT_NONE);
  ft_store_free(s);
}

static void test_case4_single_handler(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP};
  ft_resolution_t r;
  ft_resolve(s, h, 1, "jpg", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 0);
  CHECK(!ft_store_has_type(s, "jpg"));
  ft_store_free(s);
}

static void test_case5_several_ask_ticked(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP, TD};
  CHECK(ft_note_handlers(s, h, 2));
  ft_resolution_t r;
  ft_resolve(s, h, 2, "mp3", false, &r);
  CHECK(r.verdict == FT_ASK && r.always);
  CHECK_EQ_INT(r.n_rows, 2);
  CHECK(!r.rows[0].is_new && !r.rows[1].is_new);
  CHECK(!r.rows[0].is_default && !r.rows[1].is_default);
  // by name: Media Player before Tape Deck
  CHECK_EQ_INT(r.rows[0].handler, 0);
  CHECK_EQ_INT(r.rows[1].handler, 1);
  ft_store_free(s);
}

static void test_case2_default_used(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP, TD};
  ft_note_handlers(s, h, 2);
  CHECK(ft_store_set_default(s, "mp3", "com.x.tapedeck"));
  ft_resolution_t r;
  ft_resolve(s, h, 2, "mp3", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 1);
  ft_store_free(s);
}

static void test_case3_new_handler_asks_once(void) {
  ft_store_t *s = fresh();
  ft_handler_t h2[] = {MP, TD};
  ft_note_handlers(s, h2, 2);
  ft_store_set_default(s, "mp3", "com.x.tapedeck");
  ft_handler_t h[] = {MP, TD, NEWAPP};
  ft_resolution_t r;
  ft_resolve(s, h, 3, "mp3", false, &r);
  CHECK(r.verdict == FT_ASK && r.always);
  CHECK_EQ_INT(r.n_rows, 3);
  CHECK(r.rows[0].handler == 1 && r.rows[0].is_default);
  int found = 0;
  for (int i = 0; i < r.n_rows; i++)
    if (h[r.rows[i].handler].id == NEWAPP.id) {
      CHECK(r.rows[i].is_new);
      found++;
    } else
      CHECK(!r.rows[i].is_new);
  CHECK_EQ_INT(found, 1);
  ft_apply_choice(s, h, 3, "mp3", -1, false);
  ft_resolve(s, h, 3, "mp3", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 1);
  ft_store_free(s);
}

static void test_removed_default_is_no_default(void) {
  ft_store_t *s = fresh();
  ft_store_set_default(s, "mp3", "com.gone");
  ft_resolution_t r;
  ft_handler_t one[] = {TD};
  ft_resolve(s, one, 1, "mp3", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 0);
  ft_handler_t two[] = {MP, TD};
  ft_resolve(s, two, 2, "mp3", false, &r);
  CHECK(r.verdict == FT_ASK && r.always);
  CHECK(!r.rows[0].is_default && !r.rows[1].is_default);
  ft_store_free(s);
}

static void test_force_ask_single_unticked(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP};
  ft_resolution_t r;
  ft_resolve(s, h, 1, "jpg", true, &r);
  CHECK(r.verdict == FT_ASK && !r.always);
  CHECK_EQ_INT(r.n_rows, 1);
  ft_store_free(s);
}

static void test_first_sight_records_without_asking(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {ED, RS};
  CHECK(ft_note_handlers(s, h, 2));
  CHECK(ft_store_is_seen(s, "lua", "net.picodeck.editor") && ft_store_is_seen(s, "lua", FT_RUN_SCRIPT_ID));
  CHECK(!ft_note_handlers(s, h, 2));
  ft_resolution_t r;
  ft_resolve(s, h, 2, "lua", false, &r);
  CHECK(r.verdict == FT_USE && strcmp(h[r.use].id, FT_RUN_SCRIPT_ID) == 0);
  ft_resolve(s, h, 2, "txt", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 0);
  ft_store_free(s);
}

static void test_new_handler_after_first_sight_is_new(void) {
  ft_store_t *s = fresh();
  ft_handler_t h2[] = {ED, RS};
  ft_note_handlers(s, h2, 2);
  ft_handler_t h[] = {ED, RS, BASIC};
  ft_resolution_t r;
  ft_resolve(s, h, 3, "lua", false, &r);
  CHECK(r.verdict == FT_ASK && r.always);
  CHECK_EQ_INT(r.n_rows, 3);
  CHECK(r.rows[0].handler == 1 && r.rows[0].is_default);  // Run script first
  for (int i = 0; i < r.n_rows; i++)
    CHECK(r.rows[i].is_new == (r.rows[i].handler == 2));
  ft_store_free(s);
}

static void test_apply_choice_always_sets_default(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP, TD};
  ft_apply_choice(s, h, 2, "mp3", 1, true);
  CHECK_STR(ft_store_default(s, "mp3"), "com.x.tapedeck");
  CHECK(ft_store_is_seen(s, "mp3", MP.id) && ft_store_is_seen(s, "mp3", TD.id));
  ft_resolution_t r;
  ft_resolve(s, h, 2, "mp3", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 1);
  ft_store_free(s);
}

static void test_apply_choice_unticked_keeps_default(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {MP, TD};
  ft_store_set_default(s, "mp3", MP.id);
  ft_apply_choice(s, h, 2, "mp3", 1, false);
  CHECK_STR(ft_store_default(s, "mp3"), MP.id);
  CHECK(ft_store_is_seen(s, "mp3", TD.id));
  ft_store_free(s);
}

static char *fmt(const ft_store_t *s, int *len) {
  char *b = ft_store_format(s, len);
  CHECK(b != NULL);
  return b;
}

static void test_store_round_trip(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {ED, RS, MP, TD};
  ft_note_handlers(s, h, 4);
  ft_store_set_default(s, "mp3", "net.picodeck.mediaplayer");
  ft_store_set_default(s, "lua", "");
  int l1, l2;
  char *a = fmt(s, &l1);
  CHECK(strstr(a, "\"lua\": {\"default\": \"\", \"seen\": [\"builtin:run-script\", \"net.picodeck.editor\"]}") != NULL);
  CHECK((int)strlen(a) == l1);
  ft_store_t *t = ft_store_new();
  CHECK(ft_store_parse(t, a, (size_t)l1));
  char *b = fmt(t, &l2);
  CHECK(l1 == l2 && memcmp(a, b, (size_t)l1) == 0);
  CHECK_STR(ft_store_default(t, "mp3"), "net.picodeck.mediaplayer");
  umm_free(a);
  umm_free(b);
  ft_store_free(t);
  ft_store_free(s);
  // empty store
  s = fresh();
  a = fmt(s, &l1);
  t = ft_store_new();
  CHECK(ft_store_parse(t, a, (size_t)l1));
  CHECK(!ft_store_has_type(t, "mp3"));
  umm_free(a);
  ft_store_free(t);
  ft_store_free(s);
}

static void test_store_parse_tolerant(void) {
  ft_store_t *s = fresh();
  const char *j =
      " {\"mp3\" : { \"seen\":[ \"com.x.tapedeck\" , \"bad id\", \"a\\u0041\" ],"
      " \"extra\": {\"a\":[1,2.5e3,-0.5E-2,true,null,{\"b\":\"c\\\"d\"}]}, \"default\":\"com.x.tapedeck\"},"
      "\"BAD\": {\"default\": \"com.x.tapedeck\"}, \"toolongext\": {}, "
      "\"jpg\": {\"default\": \"nope nope\", \"seen\": []}}\n";
  CHECK(ft_store_parse(s, j, strlen(j)));
  CHECK_STR(ft_store_default(s, "mp3"), "com.x.tapedeck");
  CHECK(ft_store_is_seen(s, "mp3", "com.x.tapedeck"));
  CHECK(!ft_store_has_type(s, "BAD") && !ft_store_has_type(s, "toolongext"));
  CHECK(ft_store_has_type(s, "jpg"));
  CHECK_STR(ft_store_default(s, "jpg"), "");
  // not NUL-terminated: parse exactly len bytes
  const char *e = "{\"a\": {}}XXXX";
  CHECK(ft_store_parse(s, e, 9));
  CHECK(ft_store_has_type(s, "a"));
  ft_store_free(s);
}

static void test_store_damaged_is_empty(void) {
  static const char *bad[] = {
      "", "[]", "{\"mp3\":", "{\"mp3\":{\"seen\":[1]}}", "garbage",
      "{\"mp3\":{\"default\":5}}", "{\"mp3\":{}", "{\"mp3\":{}} x", "{\"mp3\":{},}",
      "{\"mp3\":{\"seen\":[\"a\",]}}", "{\"mp3\":{\"default\":\"a\\q\"}}",
      "{\"mp3\":{\"x\":tru}}", "{\"mp3\":{\"seen\":\"a\"}}", "{mp3:{}}",
      "{\"a\":{\"x\":--}}", "{\"a\":{\"x\":.}}", "{\"a\":{\"x\":1e}}", "{\"a\":{\"x\":01}}",
      "{\"a\":{\"x\":1.}}",
  };
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    ft_store_t *s = fresh();
    ft_store_set_default(s, "zip", "com.x.tapedeck");
    CHECK(!ft_store_parse(s, bad[i], strlen(bad[i])));
    CHECK(!ft_store_has_type(s, "zip") && !ft_store_has_type(s, "mp3"));
    ft_store_free(s);
  }
  // deeply nested unknown value
  char deep[400];
  strcpy(deep, "{\"a\":{\"x\":");
  for (int i = 0; i < 100; i++) strcat(deep, "[");
  ft_store_t *s = fresh();
  CHECK(!ft_store_parse(s, deep, strlen(deep)));
  ft_store_free(s);
}

static void test_store_load_missing_and_save(void) {
  sdfake_reset();
  umm_fake_fail(false);
  ft_store_t *s = ft_store_load();
  CHECK(s != NULL && !ft_store_has_type(s, "mp3"));
  ft_store_set_default(s, "mp3", TD.id);
  CHECK(ft_store_save(s));
  size_t n = 0;
  CHECK(sdfake_get(FT_STORE_PATH, &n) != NULL && n > 0);
  ft_store_free(s);
  s = ft_store_load();
  CHECK(s != NULL);
  CHECK_STR(ft_store_default(s, "mp3"), TD.id);
  ft_store_free(s);
  sdfake_put(FT_STORE_PATH, "{ junk", 6);
  s = ft_store_load();
  CHECK(s != NULL && !ft_store_has_type(s, "mp3"));
  ft_store_free(s);
}

static void test_store_load_oversized_is_empty(void) {
  sdfake_reset();
  umm_fake_fail(false);
  char *big = malloc(FT_STORE_MAX_BYTES + 1);
  memset(big, ' ', FT_STORE_MAX_BYTES + 1);
  memcpy(big, "{\"mp3\": {}}", 11);
  sdfake_put(FT_STORE_PATH, big, FT_STORE_MAX_BYTES + 1);
  ft_store_t *s = ft_store_load();
  CHECK(s != NULL && !ft_store_has_type(s, "mp3"));
  ft_store_free(s);
  sdfake_put(FT_STORE_PATH, big, FT_STORE_MAX_BYTES);   // exactly the cap loads
  s = ft_store_load();
  CHECK(s != NULL && ft_store_has_type(s, "mp3"));
  ft_store_free(s);
  free(big);
}

static void test_store_new_out_of_memory(void) {
  sdfake_reset();
  umm_fake_fail(true);
  CHECK(ft_store_new() == NULL);
  CHECK(ft_store_load() == NULL);
  umm_fake_fail(false);
  ft_store_t *s = ft_store_new();
  CHECK(s != NULL);
  umm_fake_fail(true);
  int len = 0;
  CHECK(ft_store_format(s, &len) == NULL);
  CHECK(!ft_store_save(s));
  umm_fake_fail(false);
  ft_store_free(s);
}

static void test_store_full_still_resolves(void) {
  ft_store_t *s = fresh();
  char e[16];
  for (int i = 0; i < FT_TYPES_MAX; i++) {
    snprintf(e, sizeof e, "t%d", i);
    CHECK(ft_store_add_seen(s, e, MP.id));
  }
  CHECK(!ft_store_add_seen(s, "zz9", MP.id));
  CHECK(!ft_store_set_default(s, "zz9", MP.id));
  CHECK(!ft_store_has_type(s, "zz9"));
  CHECK(ft_store_add_seen(s, "t5", TD.id));   // an existing type still takes ids
  ft_handler_t one[] = {{"x.a", "A", "zz9"}};
  ft_handler_t two[] = {{"x.a", "A", "zz9"}, {"x.b", "B", "zz9"}};
  ft_resolution_t r;
  ft_resolve(s, one, 1, "zz9", false, &r);
  CHECK(r.verdict == FT_USE);
  ft_resolve(s, two, 2, "zz9", false, &r);
  CHECK(r.verdict == FT_ASK && r.always);
  // and a full store formats and reloads
  int len;
  char *b = fmt(s, &len);
  CHECK(len <= FT_STORE_MAX_BYTES);
  ft_store_t *t = ft_store_new();
  CHECK(ft_store_parse(t, b, (size_t)len));
  CHECK(ft_store_has_type(t, "t127") && ft_store_is_seen(t, "t5", TD.id));
  umm_free(b);
  ft_store_free(t);
  (void)ft_note_handlers(s, two, 2);   // a full store: no crash, no new type
  CHECK(!ft_store_has_type(s, "zz9"));
  ft_store_free(s);
}

static void test_ids_pool_full_prunes_uninstalled(void) {
  ft_store_t *s = fresh();
  char id[32];
  for (int i = 0; i < FT_IDS_MAX - 2; i++) {
    snprintf(id, sizeof id, "old.app%d", i);
    CHECK(ft_store_add_seen(s, "old", id));
  }
  // the two keepers sit at the end of the pool
  CHECK(ft_store_add_seen(s, "txt", ED.id));
  CHECK(ft_store_set_default(s, "txt", ED.id));
  CHECK(ft_store_add_seen(s, "mp3", TD.id));
  CHECK(ft_store_set_default(s, "mp3", TD.id));
  CHECK(!ft_store_add_seen(s, "txt", "one.too.many"));
  ft_handler_t h[] = {ED, TD, MP};
  CHECK(ft_note_handlers(s, h, 3));
  CHECK(ft_store_is_seen(s, "txt", ED.id) && ft_store_is_seen(s, "mp3", TD.id));
  CHECK_STR(ft_store_default(s, "txt"), ED.id);
  CHECK_STR(ft_store_default(s, "mp3"), TD.id);
  CHECK(!ft_store_is_seen(s, "old", "old.app3") && !ft_store_is_seen(s, "old", "old.app90"));
  CHECK(ft_store_is_seen(s, "jpg", MP.id) && ft_store_is_seen(s, "lua", ED.id));
  CHECK(!ft_store_is_seen(s, "mp3", MP.id));     // mp3 had an entry: MP is new there
  CHECK(!ft_note_handlers(s, h, 3));
  ft_store_free(s);
}

static void test_note_trims_seen_to_current_handlers(void) {
  ft_store_t *s = fresh();
  ft_handler_t both[] = {MP, TD};
  ft_note_handlers(s, both, 2);
  ft_store_set_default(s, "mp3", TD.id);
  ft_handler_t only_mp[] = {MP};
  CHECK(ft_note_handlers(s, only_mp, 1));
  CHECK(!ft_store_is_seen(s, "mp3", TD.id) && ft_store_is_seen(s, "mp3", MP.id));
  CHECK_STR(ft_store_default(s, "mp3"), TD.id);   // a stored default survives its app
  CHECK(!ft_note_handlers(s, only_mp, 1));
  ft_resolution_t r;
  ft_resolve(s, only_mp, 1, "mp3", false, &r);
  CHECK(r.verdict == FT_USE && r.use == 0);
  ft_resolve(s, both, 2, "mp3", false, &r);      // the app comes back: asked once
  CHECK(r.verdict == FT_ASK && r.always);
  CHECK(r.rows[0].handler == 1 && r.rows[0].is_default);
  CHECK(r.rows[1].handler == 0 && !r.rows[1].is_new);
  CHECK(r.n_rows == 2);
  ft_store_free(s);
}

static void test_format_over_cap_is_null(void) {
  ft_store_t *s = fresh();
  const char *old = "{\"mp3\": {\"default\": \"\", \"seen\": []}}\n";
  sdfake_put(FT_STORE_PATH, old, strlen(old));
  char id[48], e[16];
  for (int t = 0; t < FT_TYPES_MAX; t++) {
    snprintf(e, sizeof e, "t%03d", t);
    for (int i = 0; i < FT_IDS_MAX; i++) {
      snprintf(id, sizeof id, "com.example.application.n%03d", i);
      CHECK(ft_store_add_seen(s, e, id));
    }
  }
  int len = 0;
  CHECK(ft_store_format(s, &len) == NULL);
  CHECK(!ft_store_save(s));
  size_t n = 0;
  const char *f = sdfake_get(FT_STORE_PATH, &n);
  CHECK(f && n == strlen(old) && memcmp(f, old, n) == 0);
  ft_store_free(s);
}

static void test_load_recovers_interrupted_save(void) {
  sdfake_reset();
  umm_fake_fail(false);
  const char *j = "{\"mp3\": {\"default\": \"com.x.tapedeck\", \"seen\": []}}\n";
  sdfake_put(FT_STORE_PATH ".bak", j, strlen(j));
  ft_store_t *s = ft_store_load();
  CHECK(s != NULL);
  CHECK_STR(ft_store_default(s, "mp3"), "com.x.tapedeck");
  ft_store_free(s);
}

static void test_load_unreadable_is_null(void) {
  sdfake_reset();
  umm_fake_fail(false);
  sdfake_put(FT_STORE_PATH, "{}", 2);
  sdfake_fail_reads(true);
  CHECK(ft_store_load() == NULL);
  sdfake_fail_reads(false);
  ft_store_t *s = ft_store_load();
  CHECK(s != NULL);
  ft_store_free(s);
  sdfake_put(FT_STORE_PATH, "", 0);               // empty file: an empty store
  sdfake_fail_reads(true);
  s = ft_store_load();
  CHECK(s != NULL);
  sdfake_fail_reads(false);
  ft_store_free(s);
}

static void test_ext_of(void) {
  char e[FT_EXT_MAX + 1];
  CHECK(ft_ext_of("/a/b.MP3", e)); CHECK_STR(e, "mp3");
  CHECK(ft_ext_of("/a/b.tar.gz", e)); CHECK_STR(e, "gz");
  CHECK(ft_ext_of("/a/.x.lua", e)); CHECK_STR(e, "lua");
  CHECK(ft_ext_of("b.ABCDEFGH", e)); CHECK_STR(e, "abcdefgh");
  CHECK(!ft_ext_of("/a/.lua", e)); CHECK(!ft_ext_of("/a/b", e)); CHECK(!ft_ext_of("/a.b/c", e));
  CHECK(!ft_ext_of("/a/b.", e)); CHECK(!ft_ext_of("/a/b.abcdefghi", e));
  CHECK(!ft_ext_of("/a/b.m p", e)); CHECK(!ft_ext_of("/a/b.mp3.", e));
  CHECK(!ft_ext_of("", e)); CHECK(!ft_ext_of(NULL, e));
}

static void test_kind_and_first_party(void) {
  CHECK_STR(ft_kind_name("jpg"), "picture");
  CHECK_STR(ft_kind_name("qoa"), "music");
  CHECK_STR(ft_kind_name("ima"), "disk image");
  CHECK_STR(ft_kind_name("lua"), "Lua script");
  CHECK_STR(ft_kind_name("zip"), "archive");
  CHECK(ft_kind_name("zz") == NULL);
  CHECK(ft_is_first_party("net.picodeck.x") && ft_is_first_party("com.picocalc.x"));
  CHECK(!ft_is_first_party("org.x") && ft_is_first_party(FT_RUN_SCRIPT_ID));
}

static void test_type_rows(void) {
  ft_store_t *s = fresh();
  ft_handler_t h[] = {ED, RS, MP, TD};
  ft_note_handlers(s, h, 4);
  ft_type_row_t rows[16];
  int n = ft_type_rows(s, h, 4, rows, 16);
  CHECK_EQ_INT(n, 4);
  CHECK_STR(rows[0].ext, "jpg"); CHECK_STR(rows[1].ext, "lua");
  CHECK_STR(rows[2].ext, "mp3"); CHECK_STR(rows[3].ext, "txt");
  CHECK_STR(rows[0].label, "Media Player"); CHECK_EQ_INT(rows[0].handler, 2);
  CHECK_STR(rows[1].label, "Run script");
  CHECK_STR(rows[2].label, "ask"); CHECK_EQ_INT(rows[2].handler, -1);
  CHECK_STR(rows[3].label, "Editor"); CHECK_EQ_INT(rows[3].handler, 0);
  CHECK_STR(rows[0].kind, "picture");
  CHECK_EQ_INT(ft_type_rows(s, h, 4, rows, 2), 2);
  ft_store_free(s);
}

int main(void) {
  test_case1_no_handler();
  test_case4_single_handler();
  test_case5_several_ask_ticked();
  test_case2_default_used();
  test_case3_new_handler_asks_once();
  test_removed_default_is_no_default();
  test_force_ask_single_unticked();
  test_first_sight_records_without_asking();
  test_new_handler_after_first_sight_is_new();
  test_apply_choice_always_sets_default();
  test_apply_choice_unticked_keeps_default();
  test_store_round_trip();
  test_store_parse_tolerant();
  test_store_damaged_is_empty();
  test_store_load_missing_and_save();
  test_store_load_oversized_is_empty();
  test_store_new_out_of_memory();
  test_store_full_still_resolves();
  test_ids_pool_full_prunes_uninstalled();
  test_note_trims_seen_to_current_handlers();
  test_format_over_cap_is_null();
  test_load_recovers_interrupted_save();
  test_load_unreadable_is_null();
  test_ext_of();
  test_kind_and_first_party();
  test_type_rows();
  return check_report("test_file_types");
}
