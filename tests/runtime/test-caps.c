/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-caps.c - the capability sandbox (tallow 0.18): tlw_caps_apply in
 * subprocesses, since a sandbox cannot be lifted once applied. The
 * filesystem cases skip on kernels without Landlock, and off Linux, where
 * nothing is enforced, every enforcement case does.
 */

#include "tallow-rt.h"
#include "tlw-test.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>

/* errno of opening `path` with `flags` (0 when it opened) */
static gint
open_errno(
	const gchar    *path,
	gint            flags
){
	gint fd;

	fd = open(path, flags | O_CLOEXEC, 0600);
	if (fd < 0)
		return errno;
	close(fd);
	return 0;
}

/* errno of socket(domain, SOCK_STREAM) (0 when it worked) */
static gint
socket_errno(
	gint    domain
){
	gint fd;

	fd = socket(domain, SOCK_STREAM, 0);
	if (fd < 0)
		return errno;
	close(fd);
	return 0;
}

/* fs("/tmp"): /tmp is readable and writable, /etc/passwd and /var/tmp are not */
static void
test_caps_fs(
	void
){
	if (tlw_caps_landlock_abi() < 1) {
		g_test_skip("the kernel has no Landlock");
		return;
	}
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "fs:/tmp", NULL };
		g_autofree gchar *path = g_strdup_printf("/tmp/tlw-test-caps-%d", (gint)getpid());

		g_assert_true(tlw_caps_apply(caps));
		g_assert_true(tlw_caps_active());
		g_assert_cmpint(open_errno("/etc/passwd", O_RDONLY), ==, EACCES);
		g_assert_cmpint(open_errno("/var/tmp/tlw-test-caps", O_WRONLY | O_CREAT), ==, EACCES);
		g_assert_cmpint(open_errno(path, O_WRONLY | O_CREAT), ==, 0);
		g_assert_cmpint(open_errno(path, O_RDONLY), ==, 0);
		g_assert_cmpint(unlink(path), ==, 0);
		/* the baseline keeps the libraries and /dev/null */
		g_assert_cmpint(open_errno("/dev/null", O_WRONLY), ==, 0);
		g_assert_cmpint(open_errno("/usr", O_RDONLY | O_DIRECTORY), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* fs.read("/etc"): read-only beneath the path */
static void
test_caps_fs_read(
	void
){
	if (tlw_caps_landlock_abi() < 1) {
		g_test_skip("the kernel has no Landlock");
		return;
	}
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "fs.read:/etc", NULL };

		tlw_caps_apply(caps);
		g_assert_cmpint(open_errno("/etc/passwd", O_RDONLY), ==, 0);
		g_assert_cmpint(open_errno("/etc/tlw-test-caps", O_WRONLY | O_CREAT), ==, EACCES);
		g_assert_cmpint(open_errno("/tmp/tlw-test-caps", O_WRONLY | O_CREAT), ==, EACCES);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* where nothing can be enforced, apply says so and never claims a sandbox */
static void
test_caps_unavailable(
	void
){
#ifdef __linux__
	g_test_skip("this kernel can enforce capabilities");
#else
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "fs:/tmp", NULL };

		g_assert_false(tlw_caps_apply(caps));
		g_assert_false(tlw_caps_active());
		g_assert_cmpint(tlw_caps_landlock_abi(), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stderr("*sandbox: not available on this system*");
#endif
}

/* no exec, no net: execve and inet sockets are refused, unix sockets work */
static void
test_caps_exec_net(
	void
){
#ifndef __linux__
	g_test_skip("seccomp is Linux's");
	return;
#endif
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "env", "ffi", NULL };
		const gchar *argv[] = { "/usr/bin/true", NULL };
		g_autoptr(GError) error = NULL;

		tlw_caps_apply(caps);
		g_assert_false(g_spawn_sync(NULL, (gchar **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, NULL,
			&error));
		g_assert_nonnull(error);
		g_assert_cmpint(socket_errno(AF_INET), ==, EACCES);
		g_assert_cmpint(socket_errno(AF_INET6), ==, EACCES);
		g_assert_cmpint(socket_errno(AF_UNIX), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* exec and net granted: both work */
static void
test_caps_exec_net_granted(
	void
){
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "exec", "net", NULL };
		const gchar *argv[] = { "/usr/bin/true", NULL };
		gint status;

		tlw_caps_apply(caps);
		g_assert_true(g_spawn_sync(NULL, (gchar **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, &status,
			NULL));
		g_assert_cmpint(status, ==, 0);
		g_assert_cmpint(socket_errno(AF_INET), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* an unknown capability is reported and the rest still applied */
static void
test_caps_unknown(
	void
){
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "teleport", NULL };

		g_assert_false(tlw_caps_apply(caps));
#ifdef __linux__
		g_assert_cmpint(socket_errno(AF_INET), ==, EACCES);
#endif
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
	g_test_trap_assert_stderr("*unknown capability `teleport`*");
}

/* after tlw_caps_inhibit (an embedding host), apply does nothing */
static void
test_caps_inhibit(
	void
){
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "fs:/tmp", NULL };

		tlw_caps_inhibit();
		g_assert_false(tlw_caps_apply(caps));
		g_assert_false(tlw_caps_active());
		g_assert_cmpint(socket_errno(AF_INET), ==, 0);
		g_assert_cmpint(open_errno("/etc/passwd", O_RDONLY), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_passed();
}

/* a process that applied nothing is not sandboxed */
static void
test_caps_inactive(
	void
){
	g_assert_false(tlw_caps_active());
	g_assert_cmpint(tlw_caps_landlock_abi(), >=, 0);
}

/* tlw_caps_covers: what a declared set already allows (pure, no sandbox) */
static void
test_caps_covers(
	void
){
	static const gchar *const set[] = { "fs.read:/", "fs:~", "net.connect:443", "exec:/usr/bin", "env", NULL };
	static const gchar *const all_net[] = { "net", "exec", NULL };
	static const gchar *const port_net[] = { "net:8080", NULL };

	/* a path under a granted one, fs covering read and write */
	g_assert_true(tlw_caps_covers(set, "fs.write:~/.config/app"));
	g_assert_true(tlw_caps_covers(set, "fs:~/.local/share/app"));
	g_assert_true(tlw_caps_covers(set, "fs.write:~/.config/app/../app"));
	g_assert_true(tlw_caps_covers(set, "fs.read:/etc"));
	g_assert_false(tlw_caps_covers(set, "fs.write:/etc"));
	g_assert_false(tlw_caps_covers(set, "fs:/tmp"));
	/* a sibling that only shares a prefix is not under it */
	g_assert_false(tlw_caps_covers((const gchar *const []){ "fs:/tmp/a", NULL }, "fs:/tmp/ab"));
	g_assert_true(tlw_caps_covers((const gchar *const []){ "fs:/tmp/a", NULL }, "fs:/tmp/a/b"));
	/* ".." cannot climb out of a granted directory */
	g_assert_false(tlw_caps_covers(set, "fs.write:~/../../etc"));
	/* ports: one granted port covers itself only; net covers every right */
	g_assert_true(tlw_caps_covers(set, "net.connect:443"));
	g_assert_false(tlw_caps_covers(set, "net.connect:80"));
	g_assert_false(tlw_caps_covers(set, "net.connect"));
	g_assert_false(tlw_caps_covers(set, "net"));
	g_assert_true(tlw_caps_covers(all_net, "net.bind:22"));
	g_assert_true(tlw_caps_covers(all_net, "net"));
	g_assert_true(tlw_caps_covers(port_net, "net.connect:8080"));
	g_assert_true(tlw_caps_covers(port_net, "net:8080"));
	g_assert_false(tlw_caps_covers(port_net, "net.bind:8081"));
	/* exec: all programs covers a directory of them, a directory not all */
	g_assert_true(tlw_caps_covers(all_net, "exec:/usr/bin"));
	g_assert_true(tlw_caps_covers(set, "exec:/usr/bin/sub"));
	g_assert_false(tlw_caps_covers(set, "exec"));
	/* the plain kinds */
	g_assert_true(tlw_caps_covers(set, "env"));
	g_assert_false(tlw_caps_covers(set, "ffi"));
	g_assert_false(tlw_caps_covers(set, "gui"));
	g_assert_false(tlw_caps_covers(set, NULL));
	g_assert_false(tlw_caps_covers(NULL, "env"));
}

/* tlw_caps_sandbox_apply_within: only the covered part applies; the rest is left out */
static void
test_caps_apply_within(
	void
){
	if (tlw_caps_landlock_abi() < 1) {
		g_test_skip("the kernel has no Landlock");
		return;
	}
	if (g_test_subprocess()) {
		static const gchar *const set[] = { "fs:/tmp", NULL };
		/* named after the parent, which removes it: the child may write in it, not delete it from /tmp */
		g_autofree gchar *dir = g_strdup_printf("/tmp/tlw-test-within-%d", (gint)getppid());
		g_autofree gchar *inside = g_build_filename(dir, "f", NULL);
		g_autofree gchar *outside = g_strdup_printf("/tmp/tlw-test-within-out-%d", (gint)getpid());
		g_autofree gchar *cap = g_strdup_printf("fs:%s", dir);
		g_autoptr(GPtrArray) want = g_ptr_array_new();

		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
		tlw_caps_defer(set);
		g_assert_false(tlw_caps_active());
		g_ptr_array_add(want, cap);
		g_ptr_array_add(want, (gpointer)"fs:/var/tmp");
		/* /var/tmp is not declared: left out, so not whole */
		g_assert_false(tlw_caps_sandbox_apply_within(want));
		g_assert_true(tlw_caps_active());
		g_assert_cmpint(open_errno(inside, O_WRONLY | O_CREAT), ==, 0);
		g_assert_cmpint(open_errno(outside, O_WRONLY | O_CREAT), ==, EACCES);
		g_assert_cmpint(open_errno("/var/tmp/tlw-test-within", O_WRONLY | O_CREAT), ==, EACCES);
		/* idempotent, and sandbox_apply() now returns the same */
		g_assert_false(tlw_caps_sandbox_apply());
		g_assert_cmpint(unlink(inside), ==, 0);
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	{
		g_autofree gchar *dir = g_strdup_printf("/tmp/tlw-test-within-%d", (gint)getpid());

		(void)rmdir(dir);
	}
	g_test_trap_assert_passed();
	g_test_trap_assert_stderr("*fs:/var/tmp is not in the declared set; left out*");
}

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/caps/inactive", test_caps_inactive);
	g_test_add_func("/caps/unavailable", test_caps_unavailable);
	g_test_add_func("/caps/fs", test_caps_fs);
	g_test_add_func("/caps/fs-read", test_caps_fs_read);
	g_test_add_func("/caps/exec-net", test_caps_exec_net);
	g_test_add_func("/caps/exec-net-granted", test_caps_exec_net_granted);
	g_test_add_func("/caps/unknown", test_caps_unknown);
	g_test_add_func("/caps/inhibit", test_caps_inhibit);
	g_test_add_func("/caps/covers", test_caps_covers);
	g_test_add_func("/caps/apply-within", test_caps_apply_within);
	return g_test_run();
}
