/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-task.c - libtallow-suet's resumable calls (0.38): a call begun
 * with tallow_suet_begin_call() and run in slices by
 * tallow_suet_task_resume(); host functions that suspend the program with
 * tallow_suet_host_yield() and get the resume value as their result; the
 * step limit over every slice; cancelling at any point; the sandbox inside
 * a task; slices on different threads.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 */

#include "tallow-suet.h"
#include "tallow-suet-private.h"
#include "tlw-test.h"

#include <string.h>

/* the host module: blocking calls the host answers later */
static const gchar *GAME_MODULE =
	"module game;\n"
	"\n"
	"extern fn pull_event() -> own str = \"g_pull_event\";\n"
	"extern fn pull_num() -> i64 = \"g_pull_num\";\n"
	"extern fn sleep_tick() = \"g_sleep_tick\";\n"
	"extern fn now() -> i64 = \"g_now\";\n"
	"extern fn shutdown() = \"g_shutdown\";\n";

/* the program a computer runs */
static const gchar *PROGRAM =
	"import game;\n"
	"\n"
	"fn count_to(n: i64) -> i64 {\n"
	"\tvar i = 0;\n"
	"\tvar acc = 0;\n"
	"\twhile i < n {\n"
	"\t\tacc = (acc + i * 7) % 1000003;\n"
	"\t\ti += 1;\n"
	"\t}\n"
	"\treturn acc;\n"
	"}\n"
	"\n"
	"fn churn(n: i64) -> i64 {\n"
	"\tvar keep: [str] = [];\n"
	"\tfor i in 0..n {\n"
	"\t\tkeep.push(\"item ${i}\");\n"
	"\t}\n"
	"\treturn keep.len();\n"
	"}\n"
	"\n"
	"fn listen(n: i64) -> own str {\n"
	"\tvar out: own str = \"\";\n"
	"\tfor i in 0..n {\n"
	"\t\tlet e = pull_event();\n"
	"\t\tout = \"${out}${e};\";\n"
	"\t}\n"
	"\treturn out;\n"
	"}\n"
	"\n"
	"fn sum_nums() -> i64 {\n"
	"\tlet a = pull_num();\n"
	"\tlet b = pull_num();\n"
	"\treturn a + b * 10 + now();\n"
	"}\n"
	"\n"
	"fn ticks(n: i64) -> i64 {\n"
	"\tfor i in 0..n {\n"
	"\t\tsleep_tick();\n"
	"\t}\n"
	"\treturn n;\n"
	"}\n"
	"\n"
	"fn wait_forever() -> i64 {\n"
	"\tvar n = 0;\n"
	"\twhile true {\n"
	"\t\tsleep_tick();\n"
	"\t\tn += count_to(100);\n"
	"\t}\n"
	"\treturn n;\n"
	"}\n"
	"\n"
	"fn stop_me() -> i64 {\n"
	"\tlet x = count_to(50);\n"
	"\tshutdown();\n"
	"\treturn x + count_to(1000000);\n"
	"}\n"
	"\n"
	"fn read_hostname(spin: i64) -> own str {\n"
	"\tlet n = count_to(spin);\n"
	"\treturn match read_file(\"/etc/hostname\") {\n"
	"\t\tok s => \"read ${n}\",\n"
	"\t\terr e => \"${e.message} ${n}\",\n"
	"\t};\n"
	"}\n"
	"\n"
	"fn home(spin: i64) -> own str {\n"
	"\tlet n = count_to(spin);\n"
	"\treturn \"${getenv(\"HOME\") ?? \"\"} ${n}\";\n"
	"}\n"
	"\n"
	"fn boom(spin: i64) -> i64 {\n"
	"\tlet n = count_to(spin);\n"
	"\tpanic(\"kaboom ${n}\");\n"
	"\treturn 0;\n"
	"}\n";

/* ---- host functions ---- */

/* how many times each was called */
static gint pulls;
static gint sleeps;

/* a blocking call: suspends in a task; answered at once in a plain call */
static gboolean
g_pull_event(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)args; (void)n_args; (void)user_data; (void)error;
	pulls++;
	if (tallow_suet_host_yield(self)) {
		/* dropped: the resume value is the result */
		g_value_init(result, G_TYPE_STRING);
		g_value_set_string(result, "ignored");
		return TRUE;
	}
	g_value_init(result, G_TYPE_STRING);
	g_value_set_string(result, "direct");
	return TRUE;
}

static gboolean
g_pull_num(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)args; (void)n_args; (void)result; (void)user_data;
	pulls++;
	if (tallow_suet_host_yield(self))
		return TRUE;
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK, "pull_num blocks");
	return FALSE;
}

static gboolean
g_sleep_tick(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)args; (void)n_args; (void)result; (void)user_data; (void)error;
	sleeps++;
	tallow_suet_host_yield(self);
	return TRUE;
}

/* an ordinary host function, answered at once */
static gboolean
g_now(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	(void)self; (void)args; (void)n_args; (void)user_data; (void)error;
	g_value_init(result, G_TYPE_INT64);
	g_value_set_int64(result, 1000);
	return TRUE;
}

/* the task the game shuts down from inside a host function */
static TallowSuetTask *shutdown_task;

static gboolean
g_shutdown(TallowSuet *self, const GValue *args, guint n_args, GValue *result, gpointer user_data, GError **error)
{
	g_autoptr(GError) busy = NULL;

	(void)self; (void)args; (void)n_args; (void)result; (void)user_data; (void)error;
	if (shutdown_task != NULL) {
		/* a slice cannot be resumed from within itself */
		g_assert_cmpint(tallow_suet_task_resume(shutdown_task, 10, &busy), ==, TALLOW_SUET_TASK_STATUS_FAILED);
		g_assert_error(busy, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
		tallow_suet_task_cancel(shutdown_task);
	}
	return TRUE;
}

static TallowSuet *
make_host(
	void
){
	TallowSuet *vm;
	g_autoptr(GError) error = NULL;

	vm = tallow_suet_new();
	tallow_suet_set_std_dir(vm, TLW_TEST_SRCDIR "/std");
	tallow_suet_add_module_source(vm, "game", GAME_MODULE);
	tallow_suet_add_host_function(vm, "g_pull_event", g_pull_event, NULL, NULL);
	tallow_suet_add_host_function(vm, "g_pull_num", g_pull_num, NULL, NULL);
	tallow_suet_add_host_function(vm, "g_sleep_tick", g_sleep_tick, NULL, NULL);
	tallow_suet_add_host_function(vm, "g_now", g_now, NULL, NULL);
	tallow_suet_add_host_function(vm, "g_shutdown", g_shutdown, NULL, NULL);
	if (!tallow_suet_load_source(vm, "computer.tlw", PROGRAM, &error))
		g_error("load: %s", error->message);
	return vm;
}

/* a task of one i64 argument */
static TallowSuetTask *
begin_int(
	TallowSuet     *vm,
	const gchar    *name,
	gint64          n
){
	g_autoptr(GError) error = NULL;
	TallowSuetTask *task;
	GValue a = G_VALUE_INIT;

	g_value_init(&a, G_TYPE_INT64);
	g_value_set_int64(&a, n);
	task = tallow_suet_begin_call(vm, name, &a, 1, &error);
	g_value_unset(&a);
	g_assert_no_error(error);
	g_assert_nonnull(task);
	return task;
}

/* resume until the task leaves RUNNING; the number of slices it took */
static gint
resume_until_not_running(
	TallowSuetTask         *task,
	guint64                 budget,
	TallowSuetTaskStatus   *status,
	GError                **error
){
	gint slices;

	slices = 0;
	do {
		*status = tallow_suet_task_resume(task, budget, error);
		slices++;
	} while (*status == TALLOW_SUET_TASK_STATUS_RUNNING);
	return slices;
}

static gint64
result_int(
	TallowSuetTask *task
){
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	gint64 n;

	g_assert_true(tallow_suet_task_get_result(task, &r, &error));
	g_assert_no_error(error);
	g_assert_true(G_VALUE_HOLDS_INT64(&r));
	n = g_value_get_int64(&r);
	g_value_unset(&r);
	return n;
}

static gchar *
result_str(
	TallowSuetTask *task
){
	g_autoptr(GError) error = NULL;
	GValue r = G_VALUE_INIT;
	gchar *s;

	g_assert_true(tallow_suet_task_get_result(task, &r, &error));
	g_assert_no_error(error);
	g_assert_true(G_VALUE_HOLDS_STRING(&r));
	s = g_value_dup_string(&r);
	g_value_unset(&r);
	return s;
}

/* ---- tests ---- */

/* a long loop over many slices gives what one call gives */
static void
test_slices(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	TallowSuetTaskStatus status;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	gint64 whole;
	gint slices;

	g_value_init(&a, G_TYPE_INT64);
	g_value_set_int64(&a, 200000);
	g_assert_true(tallow_suet_call(vm, "count_to", &a, 1, &r, &error));
	g_assert_no_error(error);
	whole = g_value_get_int64(&r);
	g_value_unset(&r);
	g_value_unset(&a);

	task = begin_int(vm, "count_to", 200000);
	g_assert_cmpint(tallow_suet_task_get_status(task), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	g_assert_true(tallow_suet_task_get_suet(task) == vm);
	/* nothing ran yet; a slice runs exactly its budget */
	g_assert_cmpint(tallow_suet_task_get_steps(task), ==, 0);
	g_assert_cmpint(tallow_suet_task_resume(task, 1000, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	g_assert_no_error(error);
	g_assert_cmpint(tallow_suet_task_get_steps(task), ==, 1000);
	/* the result is not there yet */
	g_assert_false(tallow_suet_task_get_result(task, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);

	slices = resume_until_not_running(task, 1000, &status, &error);
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_cmpint(slices, >, 100);
	g_assert_cmpint(result_int(task), ==, whole);
	/* read again; resuming an ended task answers its status again */
	g_assert_cmpint(result_int(task), ==, whole);
	g_assert_cmpint(tallow_suet_task_resume(task, 1000, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_no_error(error);

	/* budget 0: one slice to the end */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "count_to", 200000);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_cmpint(result_int(task), ==, whole);

	/* a result asked for in another type, and the call works again */
	g_value_init(&r, G_TYPE_DOUBLE);
	g_assert_true(tallow_suet_task_get_result(task, &r, &error));
	g_assert_cmpfloat(g_value_get_double(&r), ==, (gdouble)whole);
	g_value_unset(&r);
	g_assert_true(tallow_suet_call(vm, "count_to", NULL, 0, &r, &error) == FALSE);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
}

/* a host function suspends the program; the resume values are its results */
static void
test_yield(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *s = NULL;
	GValue v = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;

	pulls = 0;
	task = begin_int(vm, "listen", 2);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(tallow_suet_task_get_status(task), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(pulls, ==, 1);
	/* busy while it waits */
	g_assert_false(tallow_suet_call(vm, "count_to", NULL, 0, &r, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_clear_error(&error);
	g_assert_null(tallow_suet_begin_call(vm, "listen", NULL, 0, &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_clear_error(&error);
	g_assert_false(tallow_suet_load_source(vm, "x.tlw", "fn f() {}\n", &error));
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_BUSY);
	g_clear_error(&error);

	g_value_init(&v, G_TYPE_STRING);
	g_value_set_string(&v, "key:w");
	tallow_suet_task_set_resume_value(task, &v);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(pulls, ==, 2);
	g_value_set_string(&v, "redstone:on");
	tallow_suet_task_set_resume_value(task, &v);
	g_value_unset(&v);
	/* in small slices: the resume value is given before the first step */
	g_assert_cmpint(tallow_suet_task_resume(task, 1, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_no_error(error);
	s = result_str(task);
	g_assert_cmpstr(s, ==, "key:w;redstone:on;");

	/* integers, and an ordinary host call between the yields */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = tallow_suet_begin_call(vm, "sum_nums", NULL, 0, &error);
	g_assert_nonnull(task);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_value_init(&v, G_TYPE_INT64);
	g_value_set_int64(&v, 3);
	tallow_suet_task_set_resume_value(task, &v);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_value_set_int64(&v, 4);
	tallow_suet_task_set_resume_value(task, &v);
	g_value_unset(&v);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_cmpint(result_int(task), ==, 1043);

	/* a `()` host call resumes with no value */
	g_clear_pointer(&task, tallow_suet_task_unref);
	sleeps = 0;
	task = begin_int(vm, "ticks", 3);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_cmpint(sleeps, ==, 3);
	g_assert_cmpint(result_int(task), ==, 3);

	/* outside a task a host function cannot yield: it answers itself */
	g_clear_pointer(&task, tallow_suet_task_unref);
	g_value_init(&v, G_TYPE_INT64);
	g_value_set_int64(&v, 2);
	g_assert_true(tallow_suet_call(vm, "listen", &v, 1, &r, &error));
	g_value_unset(&v);
	g_assert_cmpstr(g_value_get_string(&r), ==, "direct;direct;");
	g_value_unset(&r);
	g_assert_false(tallow_suet_call(vm, "sum_nums", NULL, 0, &r, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK);
	g_clear_error(&error);
	g_assert_true(tallow_suet_run_source(vm, "r.tlw", "import game;\nfn main() -> int {\n\treturn pull_event().len() as int;\n}\n",
		NULL, NULL, &error));
	g_assert_no_error(error);
}

/* a resume value that does not fit the host function's result type */
static void
test_yield_bad_value(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(TallowSuetTask) again = NULL;
	g_autoptr(GError) error = NULL;
	GValue v = G_VALUE_INIT;

	task = begin_int(vm, "listen", 1);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_value_init(&v, G_TYPE_BOOLEAN);
	g_value_set_boolean(&v, TRUE);
	tallow_suet_task_set_resume_value(task, &v);
	g_value_unset(&v);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_assert_nonnull(strstr(error->message, "resume value"));
	g_clear_error(&error);
	/* the failure stays; the host is free again */
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);

	/* no resume value for a `str`: none does not fit either */
	again = begin_int(vm, "listen", 1);
	g_assert_cmpint(tallow_suet_task_resume(again, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(tallow_suet_task_resume(again, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
}

/* max-steps is one hard limit over every slice of a task */
static void
test_step_limit(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	TallowSuetTaskStatus status;
	GValue r = G_VALUE_INIT;
	gint slices;

	tallow_suet_set_max_steps(vm, 5000);
	task = begin_int(vm, "count_to", 1000000);
	slices = resume_until_not_running(task, 300, &status, &error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_clear_error(&error);
	g_assert_cmpint(slices, ==, 17);
	g_assert_cmpint(tallow_suet_task_get_steps(task), ==, 5001);

	/* yields do not start the count again */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = tallow_suet_begin_call(vm, "wait_forever", NULL, 0, &error);
	g_assert_nonnull(task);
	slices = 0;
	do {
		status = tallow_suet_task_resume(task, 0, &error);
		slices++;
	} while (status == TALLOW_SUET_TASK_STATUS_YIELDED);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_LIMIT);
	g_clear_error(&error);
	g_assert_cmpint(slices, >, 2);
	g_assert_cmpint(slices, <, 20);

	/* the host is free again: a short call fits */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "count_to", 10);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_true(tallow_suet_call(vm, "count_to", NULL, 0, &r, &error) == FALSE);
	g_clear_error(&error);

	/* a panic in a later slice */
	g_clear_pointer(&task, tallow_suet_task_unref);
	tallow_suet_set_max_steps(vm, 0);
	task = begin_int(vm, "boom", 5000);
	resume_until_not_running(task, 500, &status, &error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_PANIC);
	g_assert_nonnull(strstr(error->message, "kaboom"));
}

/* cancelling at any point: running, waiting, from a host function, by
 * dropping the task, by unloading; the heap the call made is collected */
static void
test_cancel(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	TallowSuetTask *dropped;
	GValue r = G_VALUE_INIT;
	gint64 base;

	base = _tallow_suet_heap_live(vm, TRUE);
	g_assert_cmpint(base, >=, 0);

	/* mid-run, with the call's strings alive on its frames */
	task = begin_int(vm, "churn", 100000);
	g_assert_cmpint(tallow_suet_task_resume(task, 20000, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	g_assert_cmpint(_tallow_suet_heap_live(vm, TRUE), >, base + 100);
	tallow_suet_task_cancel(task);
	g_assert_cmpint(tallow_suet_task_get_status(task), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CANCELLED);
	g_clear_error(&error);
	g_assert_cmpint(_tallow_suet_heap_live(vm, TRUE), ==, base);
	/* cancelling again does nothing */
	tallow_suet_task_cancel(task);

	/* while it waits for the host */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "listen", 3);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	tallow_suet_task_cancel(task);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CANCELLED);
	g_clear_error(&error);

	/* from a host function, during the task's own slice */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = tallow_suet_begin_call(vm, "stop_me", NULL, 0, &error);
	shutdown_task = task;
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	shutdown_task = NULL;
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CANCELLED);
	g_clear_error(&error);
	g_assert_cmpint(tallow_suet_task_get_steps(task), <, 10000);

	/* from a host function of another program the host runs meanwhile */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "listen", 3);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_YIELDED);
	shutdown_task = task;
	g_assert_true(tallow_suet_run_source(vm, "off.tlw", "import game;\nfn main() {\n\tshutdown();\n}\n", NULL, NULL,
		&error));
	shutdown_task = NULL;
	g_assert_no_error(error);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CANCELLED);
	g_clear_error(&error);

	/* dropping the last reference cancels */
	dropped = begin_int(vm, "churn", 100000);
	g_assert_cmpint(tallow_suet_task_resume(dropped, 20000, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	tallow_suet_task_unref(dropped);
	g_assert_true(tallow_suet_call(vm, "churn", NULL, 0, &r, &error) == FALSE);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_ARGS);
	g_clear_error(&error);
	g_assert_cmpint(_tallow_suet_heap_live(vm, TRUE), ==, base);

	/* unloading the program cancels its task */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "count_to", 1000000);
	g_assert_cmpint(tallow_suet_task_resume(task, 100, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	tallow_suet_unload(vm);
	g_assert_cmpint(tallow_suet_task_resume(task, 100, &error), ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_CANCELLED);
	g_clear_error(&error);
	g_assert_true(tallow_suet_load_source(vm, "computer.tlw", PROGRAM, &error));
	g_assert_no_error(error);

	/* a task outliving its TallowSuet's other references keeps it alive */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "count_to", 1000);
	g_clear_object(&vm);
	g_assert_cmpint(tallow_suet_task_resume(task, 0, &error), ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_no_error(error);
}

/* the sandbox holds inside a task, whichever slice makes the request */
static void
test_sandbox(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *s = NULL;
	TallowSuetTaskStatus status;

	tallow_suet_set_sandbox(vm, TRUE);
	/* a fallible request: the program gets the denial as an error value */
	task = begin_int(vm, "read_hostname", 3000);
	resume_until_not_running(task, 250, &status, &error);
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_DONE);
	s = result_str(task);
	g_assert_nonnull(strstr(s, "sandbox: denied reading /etc/hostname"));
	/* one that cannot fail ends the task */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "home", 3000);
	resume_until_not_running(task, 250, &status, &error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_clear_error(&error);
	/* the settings of the moment a task begins hold for all of it */
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "home", 3000);
	g_assert_cmpint(tallow_suet_task_resume(task, 250, &error), ==, TALLOW_SUET_TASK_STATUS_RUNNING);
	tallow_suet_allow_capability(vm, "env:HOME");
	resume_until_not_running(task, 250, &status, &error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_FAILED);
	g_assert_error(error, TALLOW_SUET_ERROR, TALLOW_SUET_ERROR_DENIED);
	g_clear_error(&error);
	g_clear_pointer(&task, tallow_suet_task_unref);
	task = begin_int(vm, "home", 3000);
	resume_until_not_running(task, 250, &status, &error);
	g_assert_no_error(error);
	g_assert_cmpint(status, ==, TALLOW_SUET_TASK_STATUS_DONE);
}

/* one slice per thread, one at a time */
typedef struct {
	TallowSuetTask         *task;
	TallowSuetTaskStatus    status;
} Slice;

static gpointer
run_slice(
	gpointer    data
){
	Slice *sl;
	g_autoptr(GError) error = NULL;

	sl = (Slice *)data;
	sl->status = tallow_suet_task_resume(sl->task, 5000, &error);
	g_assert_no_error(error);
	return NULL;
}

static void
test_threads(
	void
){
	g_autoptr(TallowSuet) vm = make_host();
	g_autoptr(TallowSuetTask) task = NULL;
	g_autoptr(GError) error = NULL;
	GValue a = G_VALUE_INIT;
	GValue r = G_VALUE_INIT;
	GThread *t;
	Slice sl;
	gint64 whole;
	gint slices;

	g_value_init(&a, G_TYPE_INT64);
	g_value_set_int64(&a, 100000);
	g_assert_true(tallow_suet_call(vm, "count_to", &a, 1, &r, &error));
	whole = g_value_get_int64(&r);
	g_value_unset(&r);
	g_value_unset(&a);

	task = begin_int(vm, "count_to", 100000);
	sl.task = task;
	slices = 0;
	do {
		t = g_thread_new("slice", run_slice, &sl);
		g_thread_join(t);
		slices++;
	} while (sl.status == TALLOW_SUET_TASK_STATUS_RUNNING);
	g_assert_cmpint(sl.status, ==, TALLOW_SUET_TASK_STATUS_DONE);
	g_assert_cmpint(slices, >, 10);
	g_assert_cmpint(result_int(task), ==, whole);
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/suet/task/slices", test_slices);
	g_test_add_func("/suet/task/yield", test_yield);
	g_test_add_func("/suet/task/yield-bad-value", test_yield_bad_value);
	g_test_add_func("/suet/task/step-limit", test_step_limit);
	g_test_add_func("/suet/task/cancel", test_cancel);
	g_test_add_func("/suet/task/sandbox", test_sandbox);
	g_test_add_func("/suet/task/threads", test_threads);
	return g_test_run();
}
