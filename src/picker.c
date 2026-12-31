// The newer Windows way to ask for a file (IFileOpenDialog, IFileSaveDialog), on top of the Mac's own windows. Programs call it through tables of functions.
#include "ui.h"
#define MAGIC 0x57524644u
#define NO_INTERFACE 0x80004002u
#define NOT_NOW 0x8000FFFFu
enum { OPEN, SAVE, ITEM, LIST };
// table, table2: what the program sees, for the thing itself and for its extra controls. name, folder: Windows paths. files: what the person chose, or the file of an ITEM. extras: the extra controls. group: the name for the next one
typedef struct { u64 table, table2; u32 magic, kind, refs, options, type; int n, extra; char *title, *ext, *folder, *name, **files, *kinds; u64 events; Control *extras; char *group; } Thing;
static Thing *thing(void *p) { Thing *t = p; if (t && t->magic != MAGIC) t = (Thing *)((u8 *)p - 8); return t; }

static const u32 ids[][4] = { // numbers of the classes and interfaces, 4 bytes at a time
  {0xDC1C5A9C, 0x4DDEE88A, 0xF860A1A5, 0xF7AE202A}, {0xC0B4E2F3, 0x4773BA21, 0x5E33BA8D, 0x8BEB46C9}, {0, 0, 0xC0, 0x46000000}, {0xB4DB1657, 0x485E70D7, 0xCB6F3E8E, 0x02185C5A}, {0x42F85136, 0x439CDB7E, 0x07E4F185, 0xC85F135D},
  {0xD57C7288, 0x4768D4AD, 0x969D02BE, 0x60D93295}, {0x84BCCD23, 0x4CDB5FDE, 0x64AFA4AE, 0xAB783DB8}, {0xE6FDD21A, 0x4975163F, 0x9FA68C9C, 0x3470A31B}, {0x43826D1E, 0x42EEE718, 0xE2A155BC, 0xFE7BC361}, {0xB63EA76D, 0x456F1F85, 0x15489CA1, 0x8B85FA9E}};
enum { C_OPEN, C_SAVE, I_UNKNOWN, I_MODAL, I_DIALOG, I_OPEN, I_SAVE, I_CUSTOM, I_ITEM, I_LIST };
static int which(const void *id) { for (int i = 0; id && i <= I_LIST; i++) if (!memcmp(ids[i], id, 16)) return i; return -1; }

#define BASE "Query Add Release "
#define DIALOG BASE "Show Types SetType GetType Advise Unadvise SetOptions GetOptions UsualFolder SetFolder GetFolder Result SetName GetName SetTitle ok2 ok2 Result ok3 SetExt ok2 ok2 ok1 ok2 "
static const char *const tables[] = {DIALOG "Results Results", DIALOG "ok2 no2 no3 no2 no5", BASE "no5 Parent ItemName Attributes Compare", BASE "no5 no4 no4 ListAttributes Count At no2",
  BASE "AddDrop AddButton AddButton AddList AddRadio AddCheck AddEdit ok2 AddText SetLabel State SetState GetText SetText GetExtra SetExtra AddItem RemoveItem RemoveItems State4 ok4 GetExtra SetExtra Group EndGroup ok2 ItemText"};
static u64 table(int i) { // made once, in memory that the program can see
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static u64 made[5]; pthread_mutex_lock(&lock);
  if (!made[i]) { void *t = need(mem_alloc(40 * 8, 1)); char *all = strdup(tables[i]), *rest = all, *one, name[40]; for (int k = 0; (one = strsep(&rest, " "));) if (*one) { snprintf(name, sizeof name, "-pick%s", one); putp(t, k++, (u64)need(find_builtin(name))); } free(all); made[i] = (u64)t; }
  pthread_mutex_unlock(&lock); return made[i];
}
static Thing *make(int kind) { Thing *t = need(mem_alloc(sizeof *t, 1)); putp(&t->table, 0, table(kind)); if (kind <= SAVE) putp(&t->table2, 0, table(4)); t->magic = MAGIC; t->kind = (u32)kind; t->refs = 1; t->type = 1; t->options = kind == SAVE ? 2 : 0x1000; return t; }
static void forget(Thing *t) { for (int i = 0; i < t->n; i++) free(t->files[i]); free(t->files); t->files = NULL; t->n = 0; }
static void add(Thing *t, char *win) { t->files = need(realloc(t->files, (size_t)(t->n + 1) * sizeof *t->files)); t->files[t->n++] = win; }
static u32 item(const char *win, void *out) { Thing *t = make(ITEM); add(t, need(strdup(win))); putp(out, 0, (u64)t); return 0; }
static char *folder_of(const char *win) { char *r = need(strdup(win)), *cut = strrchr(r, '\\'); if (cut) cut[cut == r + 2 && r[1] == ':'] = 0; return r; } // "C:\" keeps its last sign
static void keep(char **at, const u16 *s) { free(*at); *at = s ? dup8(s) : NULL; }
static u32 event(Thing *t, int i) { return t->events ? (u32)CALL(getp((void *)getp((void *)t->events, 0), i), t->events, (u64)t) : 0; }
static void end_events(Thing *t) { u64 e = t->events; t->events = 0; if (e) CALL(getp((void *)getp((void *)e, 0), 2), e); }

// ---------- for everything ----------
static u32 WIN pickAdd_(void *p) { return __atomic_add_fetch(&thing(p)->refs, 1, __ATOMIC_SEQ_CST); }
static void forget_extras(Thing *t);
static u32 WIN pickRelease_(void *p) {
  Thing *t = thing(p); u32 left = __atomic_sub_fetch(&t->refs, 1, __ATOMIC_SEQ_CST); if (left) return left;
  end_events(t); forget(t); forget_extras(t); free(t->title); free(t->ext); free(t->folder); free(t->name); free(t->kinds); t->magic = 0; mem_free(t); return 0;
}
static u32 WIN pickQuery_(void *p, const void *id, void *out) {
  if (!out) return 0x80004003; Thing *t = thing(p); int i = which(id), box = t->kind <= SAVE; putp(out, 0, 0);
  if (box && i == I_CUSTOM) putp(out, 0, (u64)&t->table2); else if (i == I_UNKNOWN || (box && (i == I_MODAL || i == I_DIALOG)) || (t->kind == OPEN && i == I_OPEN) || (t->kind == SAVE && i == I_SAVE) || (t->kind == ITEM && i == I_ITEM) || (t->kind == LIST && i == I_LIST)) putp(out, 0, (u64)t); else return NO_INTERFACE;
  pickAdd_(p); return 0;
}
// Calls that need no work or that we do not have. The number of arguments counts in 32-bit programs.
static u32 WIN pickok1_(void *p) { return 0; } static u32 WIN pickok2_(void *p, u32 a) { return 0; } static u32 WIN pickok3_(void *p, u32 a, u32 b) { return 0; } static u32 WIN pickok4_(void *p, u32 a, u32 b, u32 c) { return 0; }
static u32 WIN pickno2_(void *p, u32 a) { return 0x80004001; } static u32 WIN pickno3_(void *p, u32 a, u32 b) { return 0x80004001; } static u32 WIN pickno4_(void *p, u32 a, u32 b, u32 c) { return 0x80004001; } static u32 WIN pickno5_(void *p, u32 a, u32 b, u32 c, u32 d) { return 0x80004001; }

// ---------- files that were chosen ----------
static u32 WIN pickItemName_(void *p, u32 how, void *out) {
  const char *f = thing(p)->files[0], *cut = strrchr(f, '\\'); if (how == 0x80068000) return 0x80070057; // no web address
  putp(out, 0, (u64)give16(how == 0x80058000 || how == 0x80028000 || how == 0x8004C000 || !cut || !cut[1] ? f : cut + 1)); return 0;
}
static u32 WIN pickParent_(void *p, void *out) { putp(out, 0, 0); char *f = folder_of(thing(p)->files[0]); u32 r = strcmp(f, thing(p)->files[0]) ? item(f, out) : 0x800401E5; free(f); return r; } // nothing is above "C:\"
static u32 attributes(const char *win) { char *m = mac_path(win); struct stat st; u32 r = 0x40000000; if (!stat(m, &st) && S_ISDIR(st.st_mode)) r |= 0x20000000; free(m); return r; } // in the file system, a folder
static u32 WIN pickAttributes_(void *p, u32 mask, u32 *out) { *out = attributes(thing(p)->files[0]) & mask; return *out != mask; }
static u32 WIN pickCompare_(void *p, void *other, u32 how, i32 *order) { *order = strcasecmp(thing(p)->files[0], thing(other)->files[0]); return *order != 0; }
static u32 WIN pickListAttributes_(void *p, u32 how, u32 mask, u32 *out) { *out = 0x40000000 & mask; return *out != mask; }
static u32 WIN pickCount_(void *p, u32 *n) { *n = (u32)thing(p)->n; return 0; }
static u32 WIN pickAt_(void *p, u32 i, void *out) { Thing *t = thing(p); putp(out, 0, 0); return i < (u32)t->n ? item(t->files[i], out) : 0x80070057; }
static u32 WIN SHCreateItemFromParsingName_(const u16 *path, void *how, const void *id, void *out) {
  putp(out, 0, 0); if (!path) return 0x80070057; if (which(id) != I_ITEM && which(id) != I_UNKNOWN) return NO_INTERFACE; char *a = dup8(path), *full = full_path(a), *m = mac_path(full); u32 r = access(m, F_OK) ? 0x80070002 : item(full, out); free(a); free(full); free(m); return r;
}

// ---------- the windows ----------
static u32 WIN pickShow_(void *p, H owner) { 
  Thing *t = thing(p); int what = t->options & 0x20 ? 2 : t->kind == SAVE ? 1 : t->options & 0x200 ? 3 : 0;
  for (;;) {
    char *name = t->name && *t->name ? t->name : NULL, *start = NULL, *m = NULL; if (name && (name[1] == ':' || *name == '\\')) start = strdup(name); else if (t->folder) asprintf(&start, "%s%s%s", t->folder, name && t->folder[strlen(t->folder) - 1] != '\\' ? "\\" : "", name ? name : ""); else if (name) start = full_path(name);
    if (start) m = mac_path(start); u32 kind = t->type; char *got = mac_choose(what, t->title, m, t->ext, t->kinds, &kind, t->extras, t->extra); free(start); free(m); forget(t); if (!got) return 0x800704C7; // the person changed their mind
    if (kind != t->type) { t->type = kind; event(t, 8); }
    for (char *c = got; *c; c += strlen(c) + 1) add(t, win_path(c)); free(got); if (event(t, 3) != 1) return 0; // the program may refuse a file. Then the window comes back
  }
}
static u32 WIN pickTypes_(void *p, u32 n, void *types) { // pairs: name, patterns
  Thing *t = thing(p); size_t used = 0; free(t->kinds); t->kinds = NULL; if (n && !types) return 0x80070057; for (u32 i = 0; i < n * 2; i++) { char *a = dup8((u16 *)getp(types, (int)i)); size_t k = strlen(a) + 1; t->kinds = need(realloc(t->kinds, used + k + 1)); memcpy(t->kinds + used, a, k); used += k; t->kinds[used] = 0; free(a); } return 0;
}
static u32 WIN pickSetType_(void *p, u32 i) { thing(p)->type = i; return 0; } static u32 WIN pickGetType_(void *p, u32 *i) { *i = thing(p)->type; return 0; }
static u32 WIN pickAdvise_(void *p, void *events, u32 *number) { Thing *t = thing(p); if (!events) return 0x80070057; end_events(t); CALL(getp((void *)getp(events, 0), 1), (u64)events); t->events = (u64)events; if (number) *number = 1; return 0; } // shortcut: one listener
static u32 WIN pickUnadvise_(void *p, u32 number) { end_events(thing(p)); return 0; }
static u32 WIN pickSetOptions_(void *p, u32 v) { thing(p)->options = v; return 0; } static u32 WIN pickGetOptions_(void *p, u32 *v) { *v = thing(p)->options; return 0; }
static u32 WIN pickSetFolder_(void *p, void *folder) { Thing *t = thing(p); if (!folder) return 0x80070057; char *f = need(strdup(thing(folder)->files[0])); free(t->folder); t->folder = f; return 0; }
static u32 WIN pickUsualFolder_(void *p, void *folder) { return thing(p)->folder ? 0 : pickSetFolder_(p, folder); }
static u32 WIN pickGetFolder_(void *p, void *out) { Thing *t = thing(p); putp(out, 0, 0); if (t->n) { char *f = folder_of(t->files[0]); u32 r = item(f, out); free(f); return r; } return t->folder ? item(t->folder, out) : NOT_NOW; }
static u32 WIN pickResult_(void *p, void *out) { Thing *t = thing(p); putp(out, 0, 0); return t->n ? item(t->files[0], out) : NOT_NOW; }
static u32 WIN pickResults_(void *p, void *out) { Thing *t = thing(p); putp(out, 0, 0); if (!t->n) return NOT_NOW; Thing *l = make(LIST); for (int i = 0; i < t->n; i++) add(l, need(strdup(t->files[i]))); putp(out, 0, (u64)l); return 0; }
static u32 WIN pickSetName_(void *p, const u16 *s) { keep(&thing(p)->name, s); return 0; }
static u32 WIN pickGetName_(void *p, void *out) { Thing *t = thing(p); const char *f = t->n ? t->files[0] : t->name ? t->name : "", *cut = strrchr(f, '\\'); putp(out, 0, (u64)give16(cut ? cut + 1 : f)); return 0; }
static u32 WIN pickSetTitle_(void *p, const u16 *s) { keep(&thing(p)->title, s); return 0; } static u32 WIN pickSetExt_(void *p, const u16 *s) { keep(&thing(p)->ext, s); return 0; }

// ---------- its extra controls (IFileDialogCustomize) ----------
// shortcut: push buttons, menus and the list on the Open button do not show, and the program hears of the values only after the window has closed
static Control *extra(Thing *t, u32 id) { for (int i = 0; i < t->extra; i++) if (t->extras[i].id == id) return &t->extras[i]; return NULL; }
static u32 add_extra(Thing *t, u32 id, int kind, const u16 *label, u32 value, const u16 *words) {
  if (extra(t, id)) return 0x8000FFFF; t->extras = need(realloc(t->extras, (size_t)(t->extra + 1) * sizeof *t->extras)); Control *c = &t->extras[t->extra++]; *c = (Control){.id = id, .kind = kind, .value = value, .state = 3, .label = label ? dup8(label) : NULL, .text = words ? dup8(words) : NULL};
  if (kind == X_HIDDEN) return 0; if (!c->label && t->group) c->label = t->group; else free(t->group); t->group = NULL; return 0;
}
static int item_at(const Control *c, u32 item) { for (int i = 0; c && i < c->items; i++) if (c->item[i] == item) return i; return -1; }
static void drop_item(Control *c, int i) { free(c->name[i]); memmove(c->name + i, c->name + i + 1, (size_t)(c->items - i - 1) * sizeof *c->name); memmove(c->item + i, c->item + i + 1, (size_t)(c->items - i - 1) * sizeof *c->item); c->items--; }
static void forget_extras(Thing *t) { for (int i = 0; i < t->extra; i++) { Control *c = &t->extras[i]; while (c->items) drop_item(c, c->items - 1); free(c->item); free(c->name); free(c->label); free(c->text); } free(t->extras); free(t->group); }
static u32 WIN pickAddDrop_(void *p, u32 id) { return add_extra(thing(p), id, X_HIDDEN, NULL, 0, NULL); } static u32 WIN pickAddButton_(void *p, u32 id, const u16 *label) { return add_extra(thing(p), id, X_HIDDEN, label, 0, NULL); }
static u32 WIN pickAddList_(void *p, u32 id) { return add_extra(thing(p), id, X_LIST, NULL, 0, NULL); } static u32 WIN pickAddRadio_(void *p, u32 id) { return add_extra(thing(p), id, X_RADIO, NULL, 0, NULL); }
static u32 WIN pickAddCheck_(void *p, u32 id, const u16 *label, u32 on) { return add_extra(thing(p), id, X_CHECK, label, on != 0, NULL); } static u32 WIN pickAddEdit_(void *p, u32 id, const u16 *words) { return add_extra(thing(p), id, X_EDIT, NULL, 0, words); }
static u32 WIN pickAddText_(void *p, u32 id, const u16 *label) { return add_extra(thing(p), id, X_TEXT, label, 0, NULL); }
static u32 WIN pickGroup_(void *p, u32 id, const u16 *label) { Thing *t = thing(p); free(t->group); t->group = label ? dup8(label) : NULL; return 0; } static u32 WIN pickEndGroup_(void *p) { Thing *t = thing(p); free(t->group); t->group = NULL; return 0; }
static u32 WIN pickSetLabel_(void *p, u32 id, const u16 *label) { Control *c = extra(thing(p), id); if (c) keep(&c->label, label); return 0; } // a separator or a group has none that we keep
static u32 WIN pickState_(void *p, u32 id, u32 *v) { Control *c = extra(thing(p), id); *v = c ? c->state : 3; return 0; } static u32 WIN pickSetState_(void *p, u32 id, u32 v) { Control *c = extra(thing(p), id); if (c) c->state = v & 3; return 0; }
static u32 WIN pickState4_(void *p, u32 id, u32 item, u32 *v) { *v = 3; return 0; }
static u32 WIN pickSetExtra_(void *p, u32 id, u32 v) { Control *c = extra(thing(p), id); if (!c) return 0x80070490; c->value = v; return 0; }
static u32 WIN pickGetExtra_(void *p, u32 id, u32 *v) { Control *c = extra(thing(p), id); *v = c ? c->value : 0; return c ? 0 : 0x80070490; }
static u32 WIN pickSetText_(void *p, u32 id, const u16 *words) { Control *c = extra(thing(p), id); if (!c) return 0x80070490; keep(&c->text, words); return 0; }
static u32 WIN pickGetText_(void *p, u32 id, void *out) { Control *c = extra(thing(p), id); putp(out, 0, 0); if (!c || c->kind != X_EDIT) return 0x80070490; putp(out, 0, (u64)give16(c->text ? c->text : "")); return 0; }
static u32 WIN pickAddItem_(void *p, u32 id, u32 item, const u16 *name) {
  Control *c = extra(thing(p), id); if (!c || item_at(c, item) >= 0 || !name) return 0x80070057; c->item = need(realloc(c->item, (size_t)(c->items + 1) * sizeof *c->item)); c->name = need(realloc(c->name, (size_t)(c->items + 1) * sizeof *c->name)); c->item[c->items] = item; c->name[c->items++] = dup8(name); return 0;
}
static u32 WIN pickItemText_(void *p, u32 id, u32 item, const u16 *name) { Control *c = extra(thing(p), id); int i = item_at(c, item); if (i < 0) return 0x80070057; keep(&c->name[i], name); return 0; }
static u32 WIN pickRemoveItem_(void *p, u32 id, u32 item) { Control *c = extra(thing(p), id); int i = item_at(c, item); if (i < 0) return 0x80070057; drop_item(c, i); return 0; }
static u32 WIN pickRemoveItems_(void *p, u32 id) { Control *c = extra(thing(p), id); if (!c) return 0x80070490; while (c->items) drop_item(c, c->items - 1); return 0; }

static u32 WIN CoCreateInstance_(const void *cls, void *outer, u32 where, const void *id, void *out) { // shortcut: only these two classes. So programs cannot make Windows shortcut files either
  if (!out) return 0x80004003; putp(out, 0, 0); int c = which(cls); if (c != C_OPEN && c != C_SAVE) return 0x80040154; if (outer) return 0x80040110; Thing *t = make(c == C_SAVE ? SAVE : OPEN); u32 r = pickQuery_(t, id, out); pickRelease_(t); return r;
}
#define F(n) {#n, (void *)n##_, #n "_"}
#define P(n) {"-pick" #n, (void *)pick##n##_, "pick" #n "_"}
const Export picker_exports[] = {F(CoCreateInstance), F(SHCreateItemFromParsingName), P(Query), P(Add), P(Release), P(ok1), P(ok2), P(ok3), P(ok4), P(no2), P(no3), P(no4), P(no5), P(ItemName), P(Parent), P(Attributes), P(Compare), P(ListAttributes), P(Count), P(At), P(Show), P(Types), P(SetType), P(GetType),
  P(Advise), P(Unadvise), P(SetOptions), P(GetOptions), P(UsualFolder), P(SetFolder), P(GetFolder), P(Result), P(Results), P(SetName), P(GetName), P(SetTitle), P(SetExt), P(AddCheck), P(SetExtra), P(GetExtra), P(State), P(State4), P(AddList), P(AddRadio), P(AddEdit), P(AddText), P(Group), P(EndGroup), P(SetLabel), P(SetState), P(SetText), P(GetText), P(AddItem), P(ItemText), P(AddDrop), P(AddButton), P(RemoveItem), P(RemoveItems), {NULL, NULL, NULL}};
