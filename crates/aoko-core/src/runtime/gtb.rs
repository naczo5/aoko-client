use crate::runtime::Runtime;
use aoko_protocol::gtb::parse_wordlist_js;
use aoko_protocol::gtb::GtbWordSolver;
use aoko_protocol::module_catalog::EnabledFlag;
use std::sync::OnceLock;
use std::time::Instant;

/// The catalog flag the GTB helper is gated on.
///
/// `module_catalog::ALL` names it `gtbhelper`, `cfg.gtbHelper` — `Clicker.GtbHelperEnabled`,
/// which `Clicker.cs:2630` checks before it touches the solver at all.
const GTB_FLAG: EnabledFlag = EnabledFlag::GtbHelper;

/// How many candidate words one solve keeps.
///
/// `Clicker.cs:2637` asks for `maxResults: 200` and renders the joined list, so the app asks
/// for the same number rather than a shorter guess at what the card wants to show.
const GTB_MAX_RESULTS: usize = 200;

/// The shipped wordlist, embedded from this crate's own assets.
///
/// The text is a copy of `Aoko/Data/gtb_wordlist.js` — the file the managed host loaded from
/// disk and `Aoko/Core/GtbWordSolver.cs` read — and it lives at
/// `crates/aoko-core/assets/gtb_wordlist.js`, in this crate's own package, for two reasons:
///
/// * `include_str!` may not reach outside the crate directory: `cargo package` rejects a path
///   that leaves the package, and the workspace is meant to be packageable;
/// * the C# tree is scheduled for deletion at sign-off (`MIGRATION_ARCHITECTURE.md` section 2),
///   and a path into it would become a compile error on the day that commit lands.
///
/// The asset's own header carries the provenance and the command that compares it against the
/// managed file, which stays the source of truth until that deletion. This is the one place the
/// two copies could drift, so the header names the comparison rather than leaving it implicit.
const WORDLIST_JS: &str = include_str!("../../assets/gtb_wordlist.js");

/// The wordlist parsed once per process, however many runtimes a test builds.
static WORDLIST: OnceLock<Vec<String>> = OnceLock::new();

/// The shipped wordlist, normalised and deduplicated.
fn wordlist() -> &'static [String] {
    WORDLIST
        .get_or_init(|| parse_wordlist_js(WORDLIST_JS))
        .as_slice()
}

/// What the GTB helper last answered, for a view to read.
///
/// A copy: [`Runtime::gtb_answer`] clones, so a render path reads it when it wants the text
/// and calls [`Runtime::poll_gtb`] — which allocates nothing on an unchanged line — every frame.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct GtbAnswer {
    /// The mask the action-bar line normalises to, e.g. `c_t`. Empty when nothing is shown.
    pub mask: String,
    /// Candidate words in wordlist order, at most `GTB_MAX_RESULTS` of them.
    pub matches: Vec<String>,
    /// The action-bar line this answer came from.
    pub line: String,
}

/// The GTB helper: one solver, the line it last answered, and that answer.
///
/// Built on the first line that passes the guards, because the solver indexes the whole
/// wordlist at construction and a runtime that never sees a GTB line should not pay for it.
pub(crate) struct GtbHelper {
    solver: GtbWordSolver,
    /// The line the last solve answered. Compared against the store's line before any work:
    /// the bridge repeats the same action bar on every frame, so this is the whole cost of a
    /// frame that changes nothing.
    last_line: String,
    mask: String,
    matches: Vec<String>,
    /// How many times the solver actually ran.
    ///
    /// This is the work evidence the tests assert: the count is deterministic, and "the same
    /// line twice does the work once" is a statement about this number, not about a clock.
    solves: usize,
}

impl GtbHelper {
    pub(crate) fn new() -> Self {
        Self {
            solver: GtbWordSolver::from_words(wordlist()),
            last_line: String::new(),
            mask: String::new(),
            matches: Vec::new(),
            solves: 0,
        }
    }
}

impl Runtime {
    /// Solves the action bar into a word, when the helper is on and the round is live.
    ///
    /// `crate::shell::Shell::render` calls this once a frame, so the steady state has to be
    /// free: an unchanged line returns after one `&str` comparison, and the guards are an
    /// atomic load, one `Arc` clone and a duration compare. Nothing here allocates unless the
    /// line is new, and then only the answer, which is the cost the solver's own bench prices.
    ///
    /// Four guards, each for a different reason:
    ///
    /// * **the module is on** — `Clicker.cs:2630` returns before touching the solver, and a
    ///   disabled helper also drops its answer, so flipping the switch on cannot publish a
    ///   result for a line that arrived while it was off;
    /// * **the link is connected** — no frame means no round to answer, and a disconnected
    ///   store still holds the last line it saw;
    /// * **the frame is fresh, inside `FRESH_STATE_MS`** — GTB rounds end, and the action bar
    ///   keeps the completed theme after one does, so a stale line is the previous round's
    ///   answer. This is the guard that makes "enabling must not retroactively solve a stale
    ///   line" true;
    /// * **no GUI is open** — the game does not draw the action bar over a menu, so the line
    ///   while one is up belongs to whatever was there before it. This one is *not* managed
    ///   parity (`UpdateGtbFromActionBar` has no such check); it is here because every other
    ///   consumer in this crate treats `gui_open` as "not gameplay", and it is reported as an
    ///   addition rather than a port.
    pub fn poll_gtb(&mut self, now: Instant) {
        if !self.controller.is_module_enabled(GTB_FLAG) {
            self.gtb = None;
            // `Clicker.cs:839`: switching the helper off clears the hint, so the frame cannot
            // keep shipping the last round's answer.
            self.controller.set_gtb_frame("", 0, "");
            return;
        }

        let Some(snapshot) = self.fresh_state(now) else {
            return;
        };
        if snapshot.state.gui_open || snapshot.state.action_bar.is_empty() {
            return;
        }

        let line = snapshot.state.action_bar.as_str();
        let helper = self.gtb.get_or_insert_with(GtbHelper::new);
        if helper.last_line == line {
            return;
        }

        // `Clicker.cs:2636` learns the finished word before it solves, which is what lets the
        // next round's one-letter mask resolve immediately. It clears the solver's memo, so it
        // must run before `solve`, not after.
        helper.solver.try_learn_solved_word(line);
        let (mask, matches) = {
            let (mask, matches) = helper.solver.solve(line, GTB_MAX_RESULTS);
            (mask.to_owned(), matches.to_vec())
        };

        helper.last_line.clear();
        helper.last_line.push_str(line);
        helper.mask = mask;
        helper.matches = matches;
        helper.solves += 1;

        // `Clicker.UpdateGtbFromActionBar`'s tail (`Clicker.cs:2643-2655`): the preview is the
        // joined matches, or `No matches` when the mask matched none, and an empty mask clears
        // the three keys rather than answering with blank strings.
        let preview = if helper.matches.is_empty() {
            String::from("No matches")
        } else {
            helper.matches.join(", ")
        };
        let (hint, count) = (helper.mask.clone(), helper.matches.len());
        self.controller.set_gtb_frame(&hint, count, &preview);
    }

    /// What the helper last answered, or `None` when there is nothing to show.
    ///
    /// A view reads this instead of the store: it is the solved word, already normalised, and
    /// reading it does no work. The copy is deliberate — a render path that wants the text asks
    /// for it when the answer changes, not every frame.
    ///
    /// `None` also covers an action bar with no mask in it — the line that reports a completed
    /// build carries no underscores, so the solver answers with an empty mask and the managed
    /// host shows `-` for it (`Clicker.SetGtbState("", 0, "")`).
    #[must_use]
    pub fn gtb_answer(&self) -> Option<GtbAnswer> {
        let helper = self.gtb.as_ref()?;
        if helper.mask.is_empty() {
            return None;
        }
        Some(GtbAnswer {
            mask: helper.mask.clone(),
            matches: helper.matches.clone(),
            line: helper.last_line.clone(),
        })
    }

    /// The answer the frame carries, regardless of who asked.
    ///
    /// One source: [`AppController::set_gtb_frame`](crate::app::AppController::set_gtb_frame) is
    /// what [`Self::poll_gtb`] writes and what the ingest thread reads for
    /// `gtbHint`/`gtbCount`/`gtbPreview`. A view that wants the same text asks the controller,
    /// not a second copy on the runtime.
    #[must_use]
    pub fn gtb_frame(&self) -> crate::app::GtbFrame {
        self.controller.gtb_frame()
    }

    /// How many times the solver has run, `0` before the first line and while the module is
    /// off.
    ///
    /// The work evidence: two polls of one line leave this at one, and no clock is involved.
    #[must_use]
    pub fn gtb_solves(&self) -> usize {
        self.gtb.as_ref().map_or(0, |helper| helper.solves)
    }
}
