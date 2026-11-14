/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-suet.c - suet, the bytecode VM: the pure step on its own (feed a
 * state, compare the next one), and the TallowSuet GObject (running,
 * limits, the sandbox, the REPL session).
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#include "tallow-suet.h"
#include "tlwsuet.h"
#include "tlw-test.h"

#include <string.h>
#include <glib/gstdio.h>

/* the standard library of this source tree */
static const gchar *
std_dir(
	void
){
	return TLW_TEST_SRCDIR "/std";
}

/* the program of a source text (asserting it compiles) */
static SuetBcProgram *
compile(
	const gchar    *source
){
	SuetBcProgram *p;

	p = tlwsuet_compile_text("t.tlw", source, std_dir());
	g_assert_nonnull(p);
	g_assert_cmpuint(p->unsupported->len, ==, 0);
	return p;
}

static gint64
top_value(
	SuetVmVm   *vm
){
	return g_array_index(vm->st, gint64, vm->st->len - 1);
}

static gint64
top_tag(
	SuetVmVm   *vm
){
	return g_array_index(vm->tg, gint64, vm->tg->len - 1);
}

/* step: one instruction at a time, the state after each is what the
 * instruction says; `return 2 + 3` in an `int` function is push, push,
 * add, trunc (to 32 bits), ret */
static void
test_step_arith(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	g_autoptr(GPtrArray) args = g_ptr_array_new();

	p = compile("fn main() -> int {\n\treturn 2 + 3;\n}\n");
	vm = suet_vm_vm_new_2(p);
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_RUNNING);
	vm = suet_vm_step(vm);
	g_assert_cmpint(top_tag(vm), ==, 2);
	g_assert_cmpint(top_value(vm), ==, 2);
	vm = suet_vm_step(vm);
	g_assert_cmpint(top_value(vm), ==, 3);
	vm = suet_vm_step(vm);
	g_assert_cmpint(top_value(vm), ==, 5);
	vm = suet_vm_step(vm);
	g_assert_cmpint(top_value(vm), ==, 5);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_RUNNING);
	vm = suet_vm_step(vm);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_HALT);
	g_assert_cmpint(top_value(vm), ==, 5);
	g_assert_cmpint(vm->steps, ==, 5);
	suet_vm_vm_free(vm);
	suet_bc_program_free(p);
}

/* an effect is a request, not an action: `print` stops the machine with
 * an Extern request whose argument is on the stack, and nothing is printed */
static void
test_step_effect(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	g_autoptr(GPtrArray) args = g_ptr_array_new();
	SuetBcExtInfo *x;

	p = compile("fn main() {\n\tprint(\"from the vm\");\n}\n");
	vm = suet_vm_vm_new_2(p);
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	vm = suet_vm_run(vm, 1000);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_EXTERN);
	g_assert_cmpint(vm->eff->u.extern_.nargs, ==, 1);
	x = g_ptr_array_index(p->exts, vm->eff->u.extern_.ext);
	g_assert_cmpstr(x->cname, ==, "tlw_print");
	g_assert_cmpstr(suet_vm_hs(vm, top_value(vm)), ==, "from the vm");
	/* the driver's answer resumes it */
	vm = suet_vm_reply(vm, 1, 0, 0);
	vm = suet_vm_run(vm, 1000);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_HALT);
	suet_vm_vm_free(vm);
	suet_bc_program_free(p);
}

/* the step is a function of the state: two machines fed the same program
 * stay identical step for step */
static void
test_step_deterministic(
	void
){
	SuetBcProgram *p;
	SuetVmVm *a;
	SuetVmVm *b;
	g_autoptr(GPtrArray) args = g_ptr_array_new();
	guint n;

	p = compile("fn fib(n: i64) -> i64 {\n\tif n < 2 {\n\t\treturn n;\n\t}\n\treturn fib(n - 1) + fib(n - 2);\n}\n"
		"fn main() -> int {\n\tvar m: {str: i64} = {};\n\tm[\"x\"] = fib(15);\n\treturn ((m[\"x\"] ?? 0) % 256) as int;\n}\n");
	a = suet_vm_vm_new_2(p);
	b = suet_vm_vm_new_2(p);
	a = suet_vm_vm_start(a, p->main_fn, p->main_args, args);
	b = suet_vm_vm_start(b, p->main_fn, p->main_args, args);
	for (n = 0; a->eff->tag == SUET_VM_EFFECT_RUNNING && n < 100000; n++) {
		a = suet_vm_step(a);
		b = suet_vm_step(b);
		g_assert_cmpint(a->pc, ==, b->pc);
		g_assert_cmpuint(a->st->len, ==, b->st->len);
		if (a->st->len > 0)
			g_assert_cmpint(top_value(a), ==, top_value(b));
	}
	g_assert_cmpint(a->eff->tag, ==, SUET_VM_EFFECT_HALT);
	/* fib(15) = 610 */
	g_assert_cmpint(top_value(a), ==, 610 % 256);
	suet_vm_vm_free(a);
	suet_vm_vm_free(b);
	suet_bc_program_free(p);
}

/* limits are enforced in the step that spends them */
static void
test_step_limits(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	g_autoptr(GPtrArray) args = g_ptr_array_new();

	p = compile("fn main() {\n\tvar i = 0;\n\twhile true {\n\t\ti += 1;\n\t}\n}\n");
	vm = suet_vm_vm_new_2(p);
	vm->max_steps = 500;
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	vm = suet_vm_run(vm, 100000);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_LIMIT);
	g_assert_cmpint(vm->steps, ==, 501);
	suet_vm_vm_free(vm);
	suet_bc_program_free(p);
}

/* the collector frees what nothing refers to and keeps what the stack does */
static void
test_step_gc(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	g_autoptr(GPtrArray) args = g_ptr_array_new();

	p = compile("fn main() -> int {\n\tvar keep: [str] = [];\n\tfor i in 0..20000 {\n\t\tlet t = \"tmp ${i}\";\n"
		"\t\tif i % 1000 == 0 {\n\t\t\tkeep.push(t);\n\t\t}\n\t}\n\treturn keep.len() as int;\n}\n");
	vm = suet_vm_vm_new_2(p);
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	vm = suet_vm_run(vm, 10000000);
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_HALT);
	g_assert_cmpint(top_value(vm), ==, 20);
	g_assert_cmpint(vm->gcs, >, 0);
	/* far fewer live objects than were allocated */
	g_assert_cmpuint(vm->heap->len - vm->free_->len, <, 10000);
	suet_vm_vm_free(vm);
	suet_bc_program_free(p);
}

/* ---- time travel (0.29) ---- */

/*
 * seeking is exact: a timeline with snapshots every 50 steps and a budget
 * of 4 (so it thins them and doubles the interval as the run grows) is
 * run to the end; then seeking to earlier and later steps, from wherever
 * the timeline is, gives the very state a plain machine reached going
 * forward (vm_digest covers the registers, the stack, the frames, the
 * heap and the counters). The program allocates and collects, so the
 * heap and the free list change under the seeks.
 */
static void
test_timeline_seek(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	SuetTlTl *tl;
	SuetTrTrace *tr;
	g_autoptr(GPtrArray) args = g_ptr_array_new();
	g_autoptr(GPtrArray) digests = g_ptr_array_new_with_free_func(g_free);
	g_autofree gchar *end = NULL;
	g_autofree gchar *again = NULL;
	gint64 targets[] = { 0, 1, 1234, 77, 2999, 50, 51, 400, 3, 2500, 1999 };
	guint i;

	p = compile("fn main() -> int {\n\tvar keep: [str] = [];\n\tvar m: {str: i64} = {};\n"
		"\tfor i in 0..300 {\n\t\tlet t = \"tmp ${i}\";\n\t\tm[t] = i;\n"
		"\t\tif i % 10 == 0 {\n\t\t\tkeep.push(t);\n\t\t}\n\t}\n\treturn (keep.len() + m.len()) as int;\n}\n");
	/* forward: the digest after every step */
	vm = suet_vm_vm_new_2(p);
	vm->gc_at = 64;
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	g_ptr_array_add(digests, suet_tl_vm_digest(vm));
	while (vm->eff->tag == SUET_VM_EFFECT_RUNNING) {
		vm = suet_vm_step(vm);
		g_ptr_array_add(digests, suet_tl_vm_digest(vm));
	}
	g_assert_cmpint(vm->eff->tag, ==, SUET_VM_EFFECT_HALT);
	g_assert_cmpint(top_value(vm), ==, 330);
	g_assert_cmpint(vm->gcs, >, 0);
	g_assert_cmpuint(digests->len, >, 3000);
	suet_vm_vm_free(vm);

	/* the timeline, run to the end */
	vm = suet_vm_vm_new_2(p);
	vm->gc_at = 64;
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	tr = suet_tr_trace_new_2(p, "t.tlw", args);
	tl = suet_tl_tl_new_2(vm, 50, 4);
	while (suet_tl_tl_alive(tl))
		tl = suet_tl_tl_step(tl, p, tr);
	g_assert_true(suet_tl_tl_ended(tl));
	g_assert_cmpuint(tl->snaps->len, <=, 4);
	g_assert_cmpint(tl->every, >, 50);
	end = suet_tl_vm_digest(tl->vm);
	g_assert_cmpstr(end, ==, g_ptr_array_index(digests, digests->len - 1));

	for (i = 0; i < G_N_ELEMENTS(targets); i++) {
		g_autofree gchar *got = NULL;

		tl = suet_tl_tl_seek(tl, p, tr, targets[i]);
		g_assert_cmpint(tl->vm->steps, ==, targets[i]);
		got = suet_tl_vm_digest(tl->vm);
		g_assert_cmpstr(got, ==, g_ptr_array_index(digests, (guint)targets[i]));
	}
	/* and on to the end again */
	tl = suet_tl_tl_seek(tl, p, tr, (gint64)digests->len + 10);
	g_assert_true(suet_tl_tl_ended(tl));
	again = suet_tl_vm_digest(tl->vm);
	g_assert_cmpstr(again, ==, g_ptr_array_index(digests, digests->len - 1));
	suet_tl_tl_free(tl);
	suet_tr_trace_free(tr);
	suet_bc_program_free(p);
}

/*
 * searching backwards lands where going forward would: a breakpoint on
 * the loop body, reverse-continued from the end, is its last hit; again,
 * the hit before; step back from there is the statement before it
 */
static void
test_timeline_backward(
	void
){
	SuetBcProgram *p;
	SuetVmVm *vm;
	SuetTlTl *tl;
	SuetTrTrace *tr;
	SuetTlDbg *dbg;
	SuetTlWant *w;
	g_autoptr(GPtrArray) args = g_ptr_array_new();
	g_autoptr(GPtrArray) files = g_ptr_array_new();
	g_autoptr(GPtrArray) fnames = g_ptr_array_new();
	g_autoptr(GArray) lines = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_autoptr(GArray) hits = g_array_new(FALSE, FALSE, sizeof(gint64));
	gint64 line = 4;
	gint64 last;
	gint64 before;

	p = compile("fn main() -> int {\n\tvar s = 0;\n\tfor i in 0..5 {\n\t\ts += i;\n\t}\n\treturn s as int;\n}\n");
	dbg = suet_tl_dbg_new_2(p);
	g_ptr_array_add(files, (gpointer)"t.tlw");
	g_array_append_val(lines, line);
	dbg = suet_tl_dbg_set_bps(dbg, p, files, lines, fnames);
	vm = suet_vm_vm_new_2(p);
	vm = suet_vm_vm_start(vm, p->main_fn, p->main_args, args);
	tr = suet_tr_trace_new_2(p, "t.tlw", args);
	tl = suet_tl_tl_new_2(vm, 7, 3);
	/* forward: every breakpoint hit, then the end */
	for (;;) {
		w = suet_tl_want_at(4, p, tl->vm);
		tl = suet_tl_tl_forward(tl, p, tr, dbg, w, 1000000);
		suet_tl_want_free(w);
		if (!tl->found)
			break;
		g_assert_cmpint(suet_tl_line_at(p, tl->vm->pc), ==, 4);
		g_array_append_val(hits, tl->vm->steps);
	}
	g_assert_true(suet_tl_tl_ended(tl));
	g_assert_cmpuint(hits->len, ==, 5);
	/* reverse continue: the last hit, then the one before */
	w = suet_tl_want_at(6, p, tl->vm);
	tl = suet_tl_tl_backward(tl, p, tr, dbg, w);
	suet_tl_want_free(w);
	g_assert_true(tl->found);
	last = g_array_index(hits, gint64, 4);
	g_assert_cmpint(tl->vm->steps, ==, last);
	w = suet_tl_want_at(6, p, tl->vm);
	tl = suet_tl_tl_backward(tl, p, tr, dbg, w);
	suet_tl_want_free(w);
	before = g_array_index(hits, gint64, 3);
	g_assert_cmpint(tl->vm->steps, ==, before);
	/* step back: a statement before, still in main, on the loop's line */
	w = suet_tl_want_at(5, p, tl->vm);
	tl = suet_tl_tl_backward(tl, p, tr, dbg, w);
	suet_tl_want_free(w);
	g_assert_true(tl->found);
	g_assert_cmpint(tl->vm->steps, <, before);
	g_assert_cmpint(suet_tl_line_at(p, tl->vm->pc), ==, 3);
	/* reverse continue past the first hit: the start */
	tl = suet_tl_tl_seek(tl, p, tr, g_array_index(hits, gint64, 0));
	w = suet_tl_want_at(6, p, tl->vm);
	tl = suet_tl_tl_backward(tl, p, tr, dbg, w);
	suet_tl_want_free(w);
	g_assert_false(tl->found);
	g_assert_cmpint(tl->vm->steps, ==, 0);
	suet_tl_tl_free(tl);
	suet_tl_dbg_free(dbg);
	suet_tr_trace_free(tr);
	suet_bc_program_free(p);
}

/* ---- the GObject ---- */

static TallowSuet *
host(
	void
){
	TallowSuet *s;

	s = tallow_suet_new();
	tallow_suet_set_std_dir(s, std_dir());
	return s;
}

static void
test_run_source(
	void
){
	g_autoptr(TallowSuet) s = host();
	g_autoptr(GError) error = NULL;
	gint status;

	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw", "fn main(args: [str]) -> int {\n\treturn args.len() as int + 40;\n}\n",
		(const gchar * const[]){ "t", "a", NULL }, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 42);
}

static void
test_errors(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;

	/* a compile error */
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() {\n\tlet x: i64 = \"no\";\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_COMPILE);
	g_assert_nonnull(strstr(error->message, "E0"));
	g_clear_error(&error);
	/* a panic does not abort the host */
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() {\n\tlet xs: [i64] = [];\n\tprint(\"${xs[3]}\");\n}\n",
		NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC);
	g_assert_nonnull(strstr(error->message, "index 3 out of range (length 0)"));
	g_clear_error(&error);
	/* nor does a violated contract */
	g_assert_false(tallow_suet_run_source(s, "t.tlw",
		"fn f(n: i64) -> i64\n\trequires n > 0\n{\n\treturn n;\n}\nfn main() {\n\tf(0);\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC);
	g_assert_nonnull(strstr(error->message, "contract violated: requires n > 0"));
	g_clear_error(&error);
	/* a construct suet cannot run is refused before anything runs */
	g_assert_false(tallow_suet_run_source(s, "t.tlw",
		"fn c() -> i64 = inline c () -> i64 {\n\treturn 1;\n}\nfn main() {\n\tc();\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_UNSUPPORTED);
	g_assert_nonnull(strstr(error->message, "inline c"));
	g_clear_error(&error);
	/* a failing fallible main */
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() ! GError {\n\tfail(\"nope\");\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_FAILED);
	g_assert_cmpstr(error->message, ==, "nope");
	g_clear_error(&error);
}

static void
test_limits(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;

	tallow_suet_set_max_steps(s, 10000);
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() {\n\twhile true {\n\t}\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_clear_error(&error);
	tallow_suet_set_max_steps(s, 0);
	tallow_suet_set_max_depth(s, 500);
	g_assert_false(tallow_suet_run_source(s, "t.tlw",
		"fn down(n: i64) -> i64 {\n\treturn down(n + 1) + 1;\n}\nfn main() {\n\tdown(0);\n}\n", NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_assert_nonnull(strstr(error->message, "call depth"));
	g_clear_error(&error);
	tallow_suet_set_max_depth(s, 100000);
	tallow_suet_set_max_memory(s, 1000000);
	g_assert_false(tallow_suet_run_source(s, "t.tlw",
		"fn main() {\n\tvar xs: [str] = [];\n\twhile true {\n\t\txs.push(\"0123456789012345678901234567890123456789\");\n\t}\n}\n",
		NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_assert_nonnull(strstr(error->message, "memory"));
	g_clear_error(&error);
}

static void
test_sandbox(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;
	gint status;

	tallow_suet_set_sandbox(s, TRUE);
	tallow_suet_allow_capability(s, "fs:/tmp");
	/* a denied fallible call is an error the program handles */
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"fn main() -> int {\n\tmatch read_file(\"/etc/hostname\") {\n\t\tok _ => return 0,\n"
		"\t\terr e => {\n\t\t\tif e.message.contains(\"sandbox: denied\") {\n\t\t\t\treturn 7;\n\t\t\t}\n\t\t\treturn 1;\n\t\t}\n\t}\n}\n",
		NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 7);
	/* allowed: under /tmp */
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"fn main() -> int {\n\tif dir_exists(\"/tmp\") {\n\t\treturn 3;\n\t}\n\treturn 4;\n}\n", NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 3);
	/* a denied call that cannot fail stops the program */
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() {\n\tprint(getenv(\"HOME\") ?? \"-\");\n}\n", NULL, NULL,
		&error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_assert_nonnull(strstr(error->message, "HOME"));
	g_clear_error(&error);
	/* commands need exec */
	g_assert_false(tallow_suet_run_source(s, "t.tlw", "fn main() {\n\tif $(true) {\n\t\tprint(\"ran\");\n\t}\n}\n",
		NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_clear_error(&error);
}

/*
 * a program's own `uses` (0.18): a host is never confined by the kernel,
 * so the driver checks the program's paths itself, and the host's set
 * narrows it further
 */
static void
test_program_caps(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;
	gint status;

	/* reading outside fs("/tmp") is an error the program handles */
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"uses fs(\"/tmp\");\n\nfn main() -> int {\n\tmatch read_file(\"/etc/hostname\") {\n\t\tok _ => return 0,\n"
		"\t\terr e => {\n\t\t\tif e.message.contains(\"not in the program's `uses`\") {\n\t\t\t\treturn 7;\n\t\t\t}\n"
		"\t\t\treturn 1;\n\t\t}\n\t}\n}\n",
		NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 7);
	/* `..` does not lead out of the grant */
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"uses fs(\"/tmp\");\n\nfn main() -> int {\n\tmatch read_file(\"/tmp/../etc/passwd\") {\n\t\tok _ => return 0,\n"
		"\t\terr e => {\n\t\t\tif e.message.contains(\"denied reading /etc/passwd\") {\n\t\t\t\treturn 8;\n\t\t\t}\n"
		"\t\t\treturn 1;\n\t\t}\n\t}\n}\n",
		NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 8);
	/* looking needs only the kind, like Landlock; writing under /tmp is granted */
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"uses fs(\"/tmp\");\n\nfn main() -> int ! GError {\n\twrite_file(\"/tmp/tallow-test-suet-caps.txt\", \"x\")?;\n"
		"\tif dir_exists(\"/etc\") && read_file(\"/tmp/tallow-test-suet-caps.txt\")? == \"x\" {\n\t\treturn 3;\n\t}\n"
		"\treturn 4;\n}\n",
		NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 3);
	/* the host's set narrows the program's: no fs.write from the host */
	tallow_suet_allow_capability(s, "fs.read:/tmp");
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw",
		"uses fs(\"/tmp\");\n\nfn main() -> int {\n\tmatch write_file(\"/tmp/tallow-test-suet-caps.txt\", \"y\") {\n"
		"\t\tok _ => return 0,\n\t\terr e => {\n\t\t\tif e.message.contains(\"(capability fs.write)\") {\n"
		"\t\t\t\treturn 9;\n\t\t\t}\n\t\t\treturn 1;\n\t\t}\n\t}\n}\n",
		NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 9);
	g_remove("/tmp/tallow-test-suet-caps.txt");
}

static void
test_gir_allowlist(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;
	gint status;
	const gchar *prog;

	if (g_getenv("TLW_HAVE_GIREPO") != NULL && g_strcmp0(g_getenv("TLW_HAVE_GIREPO"), "1") != 0) {
		g_test_skip("suet was built without libgirepository");
		return;
	}
	prog = "import GLib from gir;\nfn main() -> int {\n\treturn GLib.ascii_digit_value(55) as int;\n}\n";
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw", prog, NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 7);
	tallow_suet_allow_gir(s, "Gio");
	g_assert_false(tallow_suet_run_source(s, "t.tlw", prog, NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_assert_nonnull(strstr(error->message, "GIR allowlist"));
	g_clear_error(&error);
	tallow_suet_allow_gir(s, "GLib.ascii_digit_value");
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw", prog, NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 7);
}

/* restrict-gir: an empty allowlist then allows nothing (0.25.1) */
static void
test_restrict_gir(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;
	gint status;
	gboolean restricted;
	const gchar *prog;

	if (g_getenv("TLW_HAVE_GIREPO") != NULL && g_strcmp0(g_getenv("TLW_HAVE_GIREPO"), "1") != 0) {
		g_test_skip("suet was built without libgirepository");
		return;
	}
	prog = "import GLib from gir;\nfn main() -> int {\n\treturn GLib.ascii_digit_value(55) as int;\n}\n";
	g_assert_false(tallow_suet_get_restrict_gir(s));
	g_object_set(s, "restrict-gir", TRUE, NULL);
	g_object_get(s, "restrict-gir", &restricted, NULL);
	g_assert_true(restricted);
	g_assert_true(tallow_suet_get_restrict_gir(s));
	g_assert_false(tallow_suet_run_source(s, "t.tlw", prog, NULL, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_assert_nonnull(strstr(error->message, "GIR allowlist"));
	g_clear_error(&error);
	/* the REPL and a loaded program's calls see it too */
	g_assert_true(tallow_suet_eval(s, "import GLib from gir;", &error));
	g_assert_no_error(error);
	g_assert_false(tallow_suet_eval(s, "let d = GLib.ascii_digit_value(55);", &error));
	g_assert_nonnull(strstr(error->message, "GIR allowlist"));
	g_clear_error(&error);
	g_assert_true(tallow_suet_load_source(s, "p.tlw",
		"import GLib from gir;\nfn digit() -> i64 {\n\treturn GLib.ascii_digit_value(55) as i64;\n}\n", &error));
	g_assert_no_error(error);
	g_assert_false(tallow_suet_call(s, "digit", NULL, 0, NULL, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_clear_error(&error);
	/* a listed pattern opens what it names */
	tallow_suet_allow_gir(s, "GLib");
	status = -1;
	g_assert_true(tallow_suet_run_source(s, "t.tlw", prog, NULL, &status, &error));
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, 7);
	/* off again: the list alone decides, as before 0.25.1 */
	tallow_suet_set_restrict_gir(s, FALSE);
	g_assert_true(tallow_suet_run_source(s, "t.tlw", prog, NULL, &status, &error));
	g_assert_no_error(error);
}

static void
test_eval(
	void
){
	g_autoptr(TallowSuet) s = host();
	GError *error = NULL;

	g_assert_true(tallow_suet_eval(s, "var total = 40", &error));
	g_assert_no_error(error);
	g_assert_true(tallow_suet_eval(s, "fn add(a: i64, b: i64) -> i64 {\n\treturn a + b;\n}", &error));
	g_assert_true(tallow_suet_eval(s, "total = add(total, 2);", &error));
	g_assert_true(tallow_suet_eval(s, "assert(total == 42);", &error));
	/* a failed input leaves the session as it was */
	g_assert_false(tallow_suet_eval(s, "total = \"x\";", &error));
	g_assert_nonnull(strstr(error->message, "E0"));
	g_clear_error(&error);
	g_assert_false(tallow_suet_eval(s, "assert(total == 0);", &error));
	g_assert_nonnull(strstr(error->message, "assertion failed"));
	g_clear_error(&error);
	g_assert_true(tallow_suet_eval(s, "assert(total == 42);", &error));
	tallow_suet_reset(s);
	g_assert_false(tallow_suet_eval(s, "assert(total == 42);", &error));
	g_clear_error(&error);
}

static void
test_disassemble(
	void
){
	g_autoptr(TallowSuet) s = host();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *listing = NULL;

	listing = tallow_suet_disassemble(s, "t.tlw", "fn main() {\n\tprint(\"hi\");\n}\n", &error);
	g_assert_no_error(error);
	g_assert_nonnull(strstr(listing, "main:"));
	g_assert_nonnull(strstr(listing, "callx"));
	g_assert_nonnull(strstr(listing, "print"));
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/suet/step/arith", test_step_arith);
	g_test_add_func("/suet/step/effect", test_step_effect);
	g_test_add_func("/suet/step/deterministic", test_step_deterministic);
	g_test_add_func("/suet/step/limits", test_step_limits);
	g_test_add_func("/suet/step/gc", test_step_gc);
	g_test_add_func("/suet/timeline/seek", test_timeline_seek);
	g_test_add_func("/suet/timeline/backward", test_timeline_backward);
	g_test_add_func("/suet/object/run-source", test_run_source);
	g_test_add_func("/suet/object/errors", test_errors);
	g_test_add_func("/suet/object/limits", test_limits);
	g_test_add_func("/suet/object/sandbox", test_sandbox);
	g_test_add_func("/suet/object/program-caps", test_program_caps);
	g_test_add_func("/suet/object/gir-allowlist", test_gir_allowlist);
	g_test_add_func("/suet/object/restrict-gir", test_restrict_gir);
	g_test_add_func("/suet/object/eval", test_eval);
	g_test_add_func("/suet/object/disassemble", test_disassemble);
	return g_test_run();
}
