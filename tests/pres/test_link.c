/* What pres_link has to follow and to refuse (link_check.py): small objects built
 * from this file, each with a part of it (LINK_PART). The two game objects have a
 * static function of the same name, rest_of: the first one's is clean, the second
 * one's writes a global.
 *
 *   0  the presenter's: its draw calls LINK_CALLS
 *   1  a game object: link_good, through its own rest_of
 *   2  another: link_bad, which calls link_good, then its own rest_of (so what was
 *      seen of the first one's must not stand for it), and link_tail, whose last act
 *      is that call: a jump */
#define APART __attribute__((noinline))
int link_good(int n);
#if LINK_PART == 0
int LINK_CALLS(int n);
int GamestateDraw_pres(int n);
int GamestateDraw_pres(int n) { return LINK_CALLS(n) + 1; }
#elif LINK_PART == 1
static APART int rest_of(int n) { return n % 7 * n; }
int link_good(int n) { return rest_of(n) + 1; }
#else
extern int g_link_drawn;
int g_link_drawn;
int link_bad(int n);
int link_tail(int n);
static APART int rest_of(int n) { return g_link_drawn += n; }
int link_bad(int n) { return link_good(n) + rest_of(n); }
int link_tail(int n) { return rest_of(n); }
#endif
