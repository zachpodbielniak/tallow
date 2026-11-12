/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * test-caps.c - the capability sandbox (tallow 0.18): tlw_caps_apply in
 * subprocesses, since a sandbox cannot be lifted once applied. The
 * filesystem cases skip on kernels without Landlock.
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

/* no exec, no net: execve and inet sockets are refused, unix sockets work */
static void
test_caps_exec_net(
	void
){
	if (g_test_subprocess()) {
		static const gchar *const caps[] = { "env", "ffi", NULL };
		const gchar *argv[] = { "/bin/true", NULL };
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
		const gchar *argv[] = { "/bin/true", NULL };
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
		g_assert_cmpint(socket_errno(AF_INET), ==, EACCES);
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

int
main(
	int     argc,
	char  **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/caps/inactive", test_caps_inactive);
	g_test_add_func("/caps/fs", test_caps_fs);
	g_test_add_func("/caps/fs-read", test_caps_fs_read);
	g_test_add_func("/caps/exec-net", test_caps_exec_net);
	g_test_add_func("/caps/exec-net-granted", test_caps_exec_net_granted);
	g_test_add_func("/caps/unknown", test_caps_unknown);
	g_test_add_func("/caps/inhibit", test_caps_inhibit);
	return g_test_run();
}
