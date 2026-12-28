/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-caps.c - the capability sandbox: Landlock and seccomp from a
 * program's `uses` set (tallow 0.18).
 *
 * The set arrives as strings ("fs:/tmp", "net.connect:443", "exec").
 * tlw_caps_apply() parses it into a plan, then
 *
 *   1. builds a Landlock ruleset: the filesystem rights the kernel's ABI
 *      knows are handled (denied unless a rule grants them); rules grant
 *      the baseline every GLib program needs, the paths of `fs`, the
 *      system directories `exec` runs programs from, the resolver and
 *      certificate files `net` needs, and the desktop directories of
 *      `gui`; from ABI 4 TCP bind/connect are handled too, with one rule
 *      per granted port;
 *   2. sets PR_SET_NO_NEW_PRIVS and restricts the process to the ruleset;
 *   3. installs a seccomp BPF filter (synchronised to every thread) that
 *      fails execve/execveat with EACCES without `exec` and socket() for
 *      AF_INET, AF_INET6 and AF_PACKET without `net`, and keeps io_uring
 *      (which could open sockets past the filter) and foreign syscall ABIs
 *      out.
 *
 * Raw syscalls and kernel UAPI constants only: no libseccomp. The
 * constants are defined here when the installed headers are older than
 * the kernel features they name.
 *
 * Both are Linux's. Elsewhere (macOS) the set is parsed and checked the
 * same way, but nothing confines the process: tlw_caps_apply() says so on
 * stderr and returns FALSE, and tlw_caps_active() stays FALSE. suet's own
 * sandbox (the driver's checks) does not depend on any of this.
 */

/* O_PATH */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#endif /* __linux__ */

/* ---- kernel constants (stable UAPI values) ---- */

#ifdef __linux__
#ifndef __NR_landlock_create_ruleset
#define __NR_landlock_create_ruleset (444)
#endif
#ifndef __NR_landlock_add_rule
#define __NR_landlock_add_rule (445)
#endif
#ifndef __NR_landlock_restrict_self
#define __NR_landlock_restrict_self (446)
#endif
#endif /* __linux__ */

#define TLW_LL_CREATE_RULESET_VERSION (1U << 0)
#define TLW_LL_RULE_PATH_BENEATH (1)
#define TLW_LL_RULE_NET_PORT (2)

#define TLW_LL_FS_EXECUTE (1ULL << 0)
#define TLW_LL_FS_WRITE_FILE (1ULL << 1)
#define TLW_LL_FS_READ_FILE (1ULL << 2)
#define TLW_LL_FS_READ_DIR (1ULL << 3)
#define TLW_LL_FS_REMOVE_DIR (1ULL << 4)
#define TLW_LL_FS_REMOVE_FILE (1ULL << 5)
#define TLW_LL_FS_MAKE_CHAR (1ULL << 6)
#define TLW_LL_FS_MAKE_DIR (1ULL << 7)
#define TLW_LL_FS_MAKE_REG (1ULL << 8)
#define TLW_LL_FS_MAKE_SOCK (1ULL << 9)
#define TLW_LL_FS_MAKE_FIFO (1ULL << 10)
#define TLW_LL_FS_MAKE_BLOCK (1ULL << 11)
#define TLW_LL_FS_MAKE_SYM (1ULL << 12)
#define TLW_LL_FS_REFER (1ULL << 13)
#define TLW_LL_FS_TRUNCATE (1ULL << 14)

#define TLW_LL_NET_BIND_TCP (1ULL << 0)
#define TLW_LL_NET_CONNECT_TCP (1ULL << 1)

#define TLW_LL_SCOPE_ABSTRACT_UNIX_SOCKET (1ULL << 0)
#define TLW_LL_SCOPE_SIGNAL (1ULL << 1)

/* the rights a rule on a non-directory may carry */
#define TLW_LL_FILE_RIGHTS (TLW_LL_FS_EXECUTE | TLW_LL_FS_WRITE_FILE | TLW_LL_FS_READ_FILE | TLW_LL_FS_TRUNCATE)

#define TLW_LL_READ (TLW_LL_FS_READ_FILE | TLW_LL_FS_READ_DIR)
#define TLW_LL_WRITE (TLW_LL_FS_WRITE_FILE | TLW_LL_FS_REMOVE_DIR | TLW_LL_FS_REMOVE_FILE | TLW_LL_FS_MAKE_CHAR | \
	TLW_LL_FS_MAKE_DIR | TLW_LL_FS_MAKE_REG | TLW_LL_FS_MAKE_SOCK | TLW_LL_FS_MAKE_FIFO | TLW_LL_FS_MAKE_BLOCK | \
	TLW_LL_FS_MAKE_SYM | TLW_LL_FS_REFER | TLW_LL_FS_TRUNCATE)

#ifdef __linux__
#ifndef SECCOMP_SET_MODE_FILTER
#define SECCOMP_SET_MODE_FILTER (1)
#endif
#ifndef SECCOMP_FILTER_FLAG_TSYNC
#define SECCOMP_FILTER_FLAG_TSYNC (1UL << 0)
#endif

/* the seccomp architecture of this build (no filter on others) */
#if defined(__x86_64__)
#define TLW_SECCOMP_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define TLW_SECCOMP_ARCH AUDIT_ARCH_AARCH64
#elif defined(__riscv) && __riscv_xlen == 64
#define TLW_SECCOMP_ARCH AUDIT_ARCH_RISCV64
#elif defined(__powerpc64__) && defined(__LITTLE_ENDIAN__)
#define TLW_SECCOMP_ARCH AUDIT_ARCH_PPC64LE
#elif defined(__s390x__)
#define TLW_SECCOMP_ARCH AUDIT_ARCH_S390X
#endif

/* the attribute structs, laid out as the kernel's (only the fields used) */
typedef struct
{
	guint64 handled_access_fs;
	guint64 handled_access_net;
	guint64 scoped;
} TlwLlRulesetAttr;

typedef struct
{
	guint64 allowed_access;
	gint32  parent_fd;
} __attribute__((packed)) TlwLlPathAttr;

typedef struct
{
	guint64 allowed_access;
	guint64 port;
} TlwLlPortAttr;
#endif /* __linux__ */

/* ---- the plan ---- */

typedef struct
{
	gchar   *path;
	guint64  rights;
} TlwCapsPath;

typedef struct
{
	GArray    *paths;          /* TlwCapsPath: filesystem rules */
	gboolean   net_connect;    /* TCP connect allowed */
	gboolean   net_bind;       /* TCP bind allowed */
	GArray    *connect_ports;  /* guint64: only these (empty: any) */
	GArray    *bind_ports;
	gboolean   exec;           /* processes may be started */
	gboolean   gui;            /* a display connection and its files */
	gboolean   debug;
} TlwCapsPlan;

static gboolean caps_active = FALSE;
static gboolean caps_inhibited = FALSE;

/*
 * the deferred sandbox (`uses sandbox(deferred);`): the set main recorded
 * with tlw_caps_defer(), and what the program decided about it
 */
typedef enum
{
	TLW_SANDBOX_PENDING = 0,
	TLW_SANDBOX_APPLIED,
	TLW_SANDBOX_DECLINED
} TlwSandboxState;

static gchar **caps_deferred = NULL;
static TlwSandboxState sandbox_state = TLW_SANDBOX_PENDING;
static gboolean sandbox_full = FALSE;

static void
caps_path_clear(
	gpointer    p
){
	TlwCapsPath *cp;

	cp = p;
	g_free(cp->path);
}

/* add a filesystem rule; "~" and "~/x" are the home directory */
static void
plan_path(
	TlwCapsPlan    *plan,
	const gchar    *path,
	guint64         rights
){
	TlwCapsPath cp;

	if (path == NULL || path[0] == '\0')
		return;
	if (path[0] == '~' && (path[1] == '\0' || path[1] == '/'))
		cp.path = g_build_filename(g_get_home_dir(), path + 1, NULL);
	else if (!g_path_is_absolute(path)) {
		g_autofree gchar *cwd = g_get_current_dir();

		cp.path = g_build_filename(cwd, path, NULL);
	} else
		cp.path = g_strdup(path);
	cp.rights = rights;
	g_array_append_val(plan->paths, cp);
}

/* parse "name" or "name:arg" into the plan; FALSE for an unknown name */
static gboolean
plan_add(
	TlwCapsPlan    *plan,
	const gchar    *cap
){
	g_autofree gchar *name = NULL;
	const gchar *colon;
	const gchar *arg;
	guint64 port;

	colon = strchr(cap, ':');
	name = colon != NULL ? g_strndup(cap, colon - cap) : g_strdup(cap);
	arg = colon != NULL ? colon + 1 : NULL;
	if (g_strcmp0(name, "fs") == 0)
		plan_path(plan, arg != NULL ? arg : "/", TLW_LL_READ | TLW_LL_WRITE);
	else if (g_strcmp0(name, "fs.read") == 0)
		plan_path(plan, arg != NULL ? arg : "/", TLW_LL_READ);
	else if (g_strcmp0(name, "fs.write") == 0)
		plan_path(plan, arg != NULL ? arg : "/", TLW_LL_WRITE);
	else if (g_strcmp0(name, "net") == 0 || g_strcmp0(name, "net.connect") == 0 ||
	         g_strcmp0(name, "net.bind") == 0) {
		gboolean all;

		/* a port narrows only the right it is given with */
		port = arg != NULL ? g_ascii_strtoull(arg, NULL, 10) : 0;
		all = g_strcmp0(name, "net") == 0;
		if (all || g_strcmp0(name, "net.connect") == 0) {
			plan->net_connect = TRUE;
			if (arg != NULL)
				g_array_append_val(plan->connect_ports, port);
		}
		if (all || g_strcmp0(name, "net.bind") == 0) {
			plan->net_bind = TRUE;
			if (arg != NULL)
				g_array_append_val(plan->bind_ports, port);
		}
	} else if (g_strcmp0(name, "exec") == 0) {
		plan->exec = TRUE;
		if (arg != NULL)
			plan_path(plan, arg, TLW_LL_FS_EXECUTE | TLW_LL_READ);
		else {
			plan_path(plan, "/usr", TLW_LL_FS_EXECUTE | TLW_LL_READ);
			plan_path(plan, "/bin", TLW_LL_FS_EXECUTE | TLW_LL_READ);
			plan_path(plan, "/sbin", TLW_LL_FS_EXECUTE | TLW_LL_READ);
			plan_path(plan, "/lib", TLW_LL_FS_EXECUTE | TLW_LL_READ);
			plan_path(plan, "/lib64", TLW_LL_FS_EXECUTE | TLW_LL_READ);
		}
	} else if (g_strcmp0(name, "gui") == 0)
		plan->gui = TRUE;
	else if (g_strcmp0(name, "env") == 0 || g_strcmp0(name, "ffi") == 0)
		; /* checked by the compiler; nothing to enforce here */
	else
		return FALSE;
	return TRUE;
}

/* the paths every sandboxed program keeps: libraries, locale, /proc/self */
static void
plan_baseline(
	TlwCapsPlan    *plan
){
	static const gchar *const read_paths[] = {
		"/usr", "/lib", "/lib64", "/etc/ld.so.cache", "/etc/ld.so.conf", "/etc/ld.so.conf.d",
		"/etc/localtime", "/etc/locale.conf", "/etc/gconv", "/proc/self", "/proc/thread-self",
		"/sys/devices/system/cpu", "/dev/zero", "/dev/urandom", "/dev/random", NULL
	};
	static const gchar *const net_paths[] = {
		"/etc/hosts", "/etc/resolv.conf", "/etc/nsswitch.conf", "/etc/gai.conf", "/etc/host.conf",
		"/etc/services", "/etc/protocols", "/etc/ssl", "/etc/pki", "/etc/crypto-policies",
		"/etc/ca-certificates", "/etc/gnutls", NULL
	};
	guint i;

	for (i = 0; read_paths[i] != NULL; i++)
		plan_path(plan, read_paths[i], TLW_LL_READ);
	plan_path(plan, "/dev/null", TLW_LL_READ | TLW_LL_FS_WRITE_FILE);
	plan_path(plan, "/dev/full", TLW_LL_READ | TLW_LL_FS_WRITE_FILE);
	if (plan->net_connect || plan->net_bind)
		for (i = 0; net_paths[i] != NULL; i++)
			plan_path(plan, net_paths[i], TLW_LL_READ);
	if (plan->gui) {
		const gchar *rt;

		/* a desktop toolkit reads widely (themes, fonts, icons, settings)
		 * and writes its runtime, cache, config and data directories */
		plan_path(plan, "/", TLW_LL_READ);
		plan_path(plan, "/dev", TLW_LL_READ | TLW_LL_WRITE);
		rt = g_get_user_runtime_dir();
		if (rt != NULL)
			plan_path(plan, rt, TLW_LL_READ | TLW_LL_WRITE);
		plan_path(plan, g_get_user_cache_dir(), TLW_LL_READ | TLW_LL_WRITE);
		plan_path(plan, g_get_user_config_dir(), TLW_LL_READ | TLW_LL_WRITE);
		plan_path(plan, g_get_user_data_dir(), TLW_LL_READ | TLW_LL_WRITE);
	}
}

static void
caps_warn(
	const gchar    *msg
){
	g_printerr("tallow: sandbox: %s\n", msg);
}

#ifdef __linux__

/* ---- Landlock ---- */

gint
tlw_caps_landlock_abi(
	void
){
	glong abi;

	abi = syscall(__NR_landlock_create_ruleset, NULL, (gsize)0, TLW_LL_CREATE_RULESET_VERSION);
	return abi < 0 ? 0 : (gint)abi;
}

/* the filesystem rights an ABI version handles */
static guint64
fs_rights_for(
	gint    abi
){
	guint64 r;

	r = TLW_LL_READ | TLW_LL_WRITE | TLW_LL_FS_EXECUTE;
	if (abi < 2)
		r &= ~TLW_LL_FS_REFER;
	if (abi < 3)
		r &= ~TLW_LL_FS_TRUNCATE;
	return r;
}

/* add one path rule; a missing path is skipped */
static void
landlock_path(
	gint                  ruleset,
	const TlwCapsPath    *cp,
	guint64               handled,
	gboolean              debug
){
	TlwLlPathAttr attr;
	struct stat st;
	gint fd;

	fd = open(cp->path, O_PATH | O_CLOEXEC);
	if (fd < 0) {
		if (debug)
			g_printerr("tallow: sandbox: skip %s (%s)\n", cp->path, g_strerror(errno));
		return;
	}
	memset(&attr, 0, sizeof(attr));
	attr.allowed_access = cp->rights & handled;
	/* a rule on a file may only carry file rights */
	if (fstat(fd, &st) == 0 && !S_ISDIR(st.st_mode))
		attr.allowed_access &= TLW_LL_FILE_RIGHTS;
	attr.parent_fd = fd;
	if (attr.allowed_access != 0 &&
	    syscall(__NR_landlock_add_rule, ruleset, TLW_LL_RULE_PATH_BENEATH, &attr, 0) != 0) {
		g_autofree gchar *msg = g_strdup_printf("cannot add a rule for %s: %s", cp->path, g_strerror(errno));

		caps_warn(msg);
	} else if (debug)
		g_printerr("tallow: sandbox: allow %s 0x%" G_GINT64_MODIFIER "x\n", cp->path,
			(guint64)attr.allowed_access);
	close(fd);
}

/* one rule per granted port */
static void
landlock_ports(
	gint       ruleset,
	GArray    *ports,
	guint64    right
){
	TlwLlPortAttr attr;
	guint i;

	for (i = 0; i < ports->len; i++) {
		memset(&attr, 0, sizeof(attr));
		attr.allowed_access = right;
		attr.port = g_array_index(ports, guint64, i);
		if (syscall(__NR_landlock_add_rule, ruleset, TLW_LL_RULE_NET_PORT, &attr, 0) != 0)
			caps_warn("cannot add a TCP port rule");
	}
}

/* build and enforce the Landlock domain; FALSE when it could not */
static gboolean
apply_landlock(
	TlwCapsPlan    *plan
){
	TlwLlRulesetAttr attr;
	gsize attr_size;
	gint abi;
	gint ruleset;
	guint i;
	gboolean full;

	full = TRUE;
	abi = tlw_caps_landlock_abi();
	if (abi < 1) {
		caps_warn("this kernel has no Landlock; filesystem rules are not enforced");
		return FALSE;
	}
	memset(&attr, 0, sizeof(attr));
	attr.handled_access_fs = fs_rights_for(abi);
	attr_size = offsetof(TlwLlRulesetAttr, handled_access_net);
	if (abi >= 4) {
		/* a right is handled (and so denied) unless all of it is granted */
		if (!plan->net_connect || plan->connect_ports->len > 0)
			attr.handled_access_net |= TLW_LL_NET_CONNECT_TCP;
		if (!plan->net_bind || plan->bind_ports->len > 0)
			attr.handled_access_net |= TLW_LL_NET_BIND_TCP;
		attr_size = offsetof(TlwLlRulesetAttr, scoped);
	} else if ((plan->net_connect != plan->net_bind) || plan->connect_ports->len > 0 || plan->bind_ports->len > 0) {
		caps_warn("Landlock before ABI 4 cannot tell TCP connect, bind and ports apart; `net` is granted whole");
		full = FALSE;
	}
	if (abi >= 6) {
		/* no signals to processes outside the sandbox; no abstract unix
		 * sockets outside it unless a display or the network is granted */
		attr.scoped = TLW_LL_SCOPE_SIGNAL;
		if (!plan->gui && !plan->net_connect && !plan->net_bind)
			attr.scoped |= TLW_LL_SCOPE_ABSTRACT_UNIX_SOCKET;
		attr_size = sizeof(TlwLlRulesetAttr);
	}
	ruleset = (gint)syscall(__NR_landlock_create_ruleset, &attr, attr_size, 0);
	if (ruleset < 0) {
		g_autofree gchar *msg = g_strdup_printf("cannot create a Landlock ruleset: %s", g_strerror(errno));

		caps_warn(msg);
		return FALSE;
	}
	for (i = 0; i < plan->paths->len; i++)
		landlock_path(ruleset, &g_array_index(plan->paths, TlwCapsPath, i), attr.handled_access_fs, plan->debug);
	if (attr.handled_access_net & TLW_LL_NET_CONNECT_TCP)
		landlock_ports(ruleset, plan->connect_ports, TLW_LL_NET_CONNECT_TCP);
	if (attr.handled_access_net & TLW_LL_NET_BIND_TCP)
		landlock_ports(ruleset, plan->bind_ports, TLW_LL_NET_BIND_TCP);
	if (syscall(__NR_landlock_restrict_self, ruleset, 0) != 0) {
		g_autofree gchar *msg = g_strdup_printf("cannot enforce the Landlock ruleset: %s", g_strerror(errno));

		caps_warn(msg);
		full = FALSE;
	}
	close(ruleset);
	return full;
}

/* ---- seccomp ---- */

#ifdef TLW_SECCOMP_ARCH
/* append one instruction */
static void
bpf_push(
	GArray    *prog,
	guint16    code,
	guint8     jt,
	guint8     jf,
	guint32    k
){
	struct sock_filter f;

	f.code = code;
	f.jt = jt;
	f.jf = jf;
	f.k = k;
	g_array_append_val(prog, f);
}

/* `if (nr == which) return ERRNO(err);` */
static void
bpf_deny_nr(
	GArray    *prog,
	guint32    which,
	guint32    err
){
	bpf_push(prog, BPF_JMP | BPF_JEQ | BPF_K, 0, 1, which);
	bpf_push(prog, BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ERRNO | (err & SECCOMP_RET_DATA));
}
#endif

/* install the filter; FALSE when it could not */
static gboolean
apply_seccomp(
	TlwCapsPlan    *plan
){
#ifdef TLW_SECCOMP_ARCH
	g_autoptr(GArray) prog = g_array_new(FALSE, FALSE, sizeof(struct sock_filter));
	struct sock_fprog fprog;
	guint32 arg0;

	/* a foreign syscall ABI is refused outright */
	bpf_push(prog, BPF_LD | BPF_W | BPF_ABS, 0, 0, (guint32)offsetof(struct seccomp_data, arch));
	bpf_push(prog, BPF_JMP | BPF_JEQ | BPF_K, 1, 0, TLW_SECCOMP_ARCH);
	bpf_push(prog, BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ERRNO | ENOSYS);
	bpf_push(prog, BPF_LD | BPF_W | BPF_ABS, 0, 0, (guint32)offsetof(struct seccomp_data, nr));
#if defined(__x86_64__)
	/* x32 syscalls share the arch value: refuse them too */
	bpf_push(prog, BPF_JMP | BPF_JGE | BPF_K, 0, 1, 0x40000000U);
	bpf_push(prog, BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ERRNO | ENOSYS);
#endif
	if (!plan->exec) {
		bpf_deny_nr(prog, __NR_execve, EACCES);
#ifdef __NR_execveat
		bpf_deny_nr(prog, __NR_execveat, EACCES);
#endif
	}
#ifdef __NR_io_uring_setup
	/* io_uring submits socket and open operations the filter never sees */
	bpf_deny_nr(prog, __NR_io_uring_setup, ENOSYS);
#endif
	if (!plan->net_connect && !plan->net_bind) {
		/* socket(AF_INET | AF_INET6 | AF_PACKET, ...) fails with EACCES */
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
		arg0 = (guint32)offsetof(struct seccomp_data, args[0]);
#else
		arg0 = (guint32)offsetof(struct seccomp_data, args[0]) + 4;
#endif
		bpf_push(prog, BPF_JMP | BPF_JEQ | BPF_K, 0, 7, __NR_socket);
		bpf_push(prog, BPF_LD | BPF_W | BPF_ABS, 0, 0, arg0);
		bpf_deny_nr(prog, AF_INET, EACCES);
		bpf_deny_nr(prog, AF_INET6, EACCES);
		bpf_deny_nr(prog, AF_PACKET, EACCES);
	}
	bpf_push(prog, BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ALLOW);

	fprog.len = (gushort)prog->len;
	fprog.filter = (struct sock_filter *)(gpointer)prog->data;
	if (syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &fprog) != 0 &&
	    prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &fprog, 0, 0) != 0) {
		g_autofree gchar *msg = g_strdup_printf("cannot install the seccomp filter: %s", g_strerror(errno));

		caps_warn(msg);
		return FALSE;
	}
	return TRUE;
#else
	(void)plan;
	caps_warn("no seccomp filter for this architecture; `exec` and `net` are not enforced");
	return FALSE;
#endif
}

/* what the kernel can enforce of the plan; TRUE when that is all of it */
static gboolean
plan_enforce(
	TlwCapsPlan    *plan
){
	gboolean full;

	/* no_new_privs: required by both, and set-uid programs stay unprivileged */
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
		g_autofree gchar *msg = g_strdup_printf("cannot set no_new_privs: %s", g_strerror(errno));

		caps_warn(msg);
		return FALSE;
	}
	full = apply_landlock(plan);
	if (!apply_seccomp(plan))
		full = FALSE;
	caps_active = TRUE;
	return full;
}

#else /* !__linux__ */

gint
tlw_caps_landlock_abi(
	void
){
	return 0;
}

/* nothing here confines a process, and caps_active must not claim it */
static gboolean
plan_enforce(
	TlwCapsPlan    *plan
){
	(void)plan;
	caps_warn("not available on this system; the capabilities are checked by the compiler only");
	return FALSE;
}

#endif /* __linux__ */

/* ---- entry points ---- */

gboolean
tlw_caps_apply(
	const gchar *const    *caps
){
	TlwCapsPlan plan;
	gboolean full;
	guint i;

	/* an embedding host runs main in its own process: leave it alone */
	if (caps_inhibited)
		return FALSE;

	/* parse the set */
	memset(&plan, 0, sizeof(plan));
	plan.paths = g_array_new(FALSE, FALSE, sizeof(TlwCapsPath));
	g_array_set_clear_func(plan.paths, caps_path_clear);
	plan.connect_ports = g_array_new(FALSE, FALSE, sizeof(guint64));
	plan.bind_ports = g_array_new(FALSE, FALSE, sizeof(guint64));
	plan.debug = g_strcmp0(g_getenv("TLW_CAPS_DEBUG"), "1") == 0;
	full = TRUE;
	for (i = 0; caps != NULL && caps[i] != NULL; i++) {
		if (!plan_add(&plan, caps[i])) {
			g_autofree gchar *msg = g_strdup_printf("unknown capability `%s` ignored", caps[i]);

			caps_warn(msg);
			full = FALSE;
		}
	}
	plan_baseline(&plan);

	if (!plan_enforce(&plan))
		full = FALSE;
	g_array_unref(plan.paths);
	g_array_unref(plan.connect_ports);
	g_array_unref(plan.bind_ports);
	return full;
}

void
tlw_caps_defer(
	const gchar *const    *caps
){
	guint n;
	guint i;

	/* a copy: suet hands over a temporary vector */
	g_strfreev(caps_deferred);
	n = caps == NULL ? 0 : g_strv_length((gchar **)caps);
	caps_deferred = g_new0(gchar *, n + 1);
	for (i = 0; i < n; i++)
		caps_deferred[i] = g_strdup(caps[i]);
}

gboolean
tlw_caps_sandbox_apply(
	void
){
	/* a decline is final: the program said it runs unsandboxed */
	if (sandbox_state == TLW_SANDBOX_DECLINED) {
		caps_warn("sandbox_apply() after sandbox_decline() refused; the program runs without the sandbox");
		return FALSE;
	}

	/* idempotent: the first call decides */
	if (sandbox_state == TLW_SANDBOX_APPLIED)
		return sandbox_full;

	/* nothing deferred: the sandbox was applied at startup, or there is none */
	if (caps_deferred == NULL)
		return caps_active;

	/* tlw_caps_apply() honours tlw_caps_inhibit() (an embedding host) */
	sandbox_state = TLW_SANDBOX_APPLIED;
	sandbox_full = tlw_caps_apply((const gchar *const *)caps_deferred);
	return sandbox_full;
}

/* a capability path as tlw_caps_apply() resolves it ("~", relative), canonical */
static gchar *
covers_path(
	const gchar    *path
){
	g_autofree gchar *abs = NULL;

	if (path == NULL || path[0] == '\0')
		path = "/";
	if (path[0] == '~' && (path[1] == '\0' || path[1] == '/'))
		abs = g_build_filename(g_get_home_dir(), path + 1, NULL);
	else if (!g_path_is_absolute(path)) {
		g_autofree gchar *cwd = g_get_current_dir();

		abs = g_build_filename(cwd, path, NULL);
	} else
		abs = g_strdup(path);
	return g_canonicalize_filename(abs, NULL);
}

/* is `inner` the directory `outer` or under it */
static gboolean
covers_under(
	const gchar    *inner,
	const gchar    *outer
){
	g_autofree gchar *i = covers_path(inner);
	g_autofree gchar *o = covers_path(outer);
	gsize n;

	if (g_strcmp0(o, "/") == 0)
		return TRUE;
	n = strlen(o);
	return strncmp(i, o, n) == 0 && (i[n] == '\0' || i[n] == '/');
}

/* does the single granted entry `g` allow everything `cap` allows */
static gboolean
covers_one(
	const gchar    *g,
	const gchar    *cap
){
	g_autofree gchar *gname = NULL;
	g_autofree gchar *cname = NULL;
	const gchar *gcolon;
	const gchar *ccolon;
	const gchar *garg;
	const gchar *carg;

	gcolon = strchr(g, ':');
	ccolon = strchr(cap, ':');
	gname = gcolon != NULL ? g_strndup(g, gcolon - g) : g_strdup(g);
	cname = ccolon != NULL ? g_strndup(cap, ccolon - cap) : g_strdup(cap);
	garg = gcolon != NULL ? gcolon + 1 : NULL;
	carg = ccolon != NULL ? ccolon + 1 : NULL;

	/* filesystem: a path under a granted one, `fs` covering read and write */
	if (g_str_has_prefix(cname, "fs")) {
		if (g_strcmp0(gname, "fs") != 0 && g_strcmp0(gname, cname) != 0)
			return FALSE;
		return covers_under(carg != NULL ? carg : "/", garg != NULL ? garg : "/");
	}

	/* network: `net` covers both rights; a right without a port covers it with one */
	if (g_str_has_prefix(cname, "net")) {
		if (g_strcmp0(gname, "net") == 0) {
			if (garg == NULL)
				return TRUE;
			/* "net:N" grants port N each way: only that port is covered */
			return carg != NULL && g_ascii_strtoull(carg, NULL, 10) == g_ascii_strtoull(garg, NULL, 10);
		}
		if (g_strcmp0(gname, cname) != 0)
			return FALSE;
		if (garg == NULL)
			return TRUE;
		return carg != NULL && g_ascii_strtoull(carg, NULL, 10) == g_ascii_strtoull(garg, NULL, 10);
	}

	/* exec: all programs covers one directory of them */
	if (g_strcmp0(cname, "exec") == 0) {
		if (g_strcmp0(gname, "exec") != 0)
			return FALSE;
		if (garg == NULL)
			return TRUE;
		return carg != NULL && covers_under(carg, garg);
	}

	/* env, ffi, gui: themselves */
	return g_strcmp0(gname, cname) == 0 && carg == NULL;
}

gboolean
tlw_caps_covers(
	const gchar *const    *granted,
	const gchar           *cap
){
	guint i;

	if (cap == NULL)
		return FALSE;
	for (i = 0; granted != NULL && granted[i] != NULL; i++) {
		if (covers_one(granted[i], cap))
			return TRUE;
	}
	return FALSE;
}

gboolean
tlw_caps_sandbox_apply_within(
	GPtrArray      *caps
){
	g_autoptr(GPtrArray) subset = NULL;
	gboolean covered;
	guint i;

	/* the same gates as tlw_caps_sandbox_apply(): a decline is final, the first call decides */
	if (sandbox_state == TLW_SANDBOX_DECLINED) {
		caps_warn("sandbox_apply_within() after sandbox_decline() refused; the program runs without the sandbox");
		return FALSE;
	}
	if (sandbox_state == TLW_SANDBOX_APPLIED)
		return sandbox_full;
	if (caps_deferred == NULL)
		return caps_active;

	/* only what the declared set covers: a mistake narrows, never widens */
	subset = g_ptr_array_new();
	covered = TRUE;
	for (i = 0; caps != NULL && i < caps->len; i++) {
		const gchar *cap = (const gchar *)g_ptr_array_index(caps, i);

		if (tlw_caps_covers((const gchar *const *)caps_deferred, cap))
			g_ptr_array_add(subset, (gpointer)cap);
		else {
			g_autofree gchar *msg = g_strdup_printf("%s is not in the declared set; left out", cap != NULL ? cap : "(null)");

			caps_warn(msg);
			covered = FALSE;
		}
	}
	g_ptr_array_add(subset, NULL);

	sandbox_state = TLW_SANDBOX_APPLIED;
	sandbox_full = tlw_caps_apply((const gchar *const *)subset->pdata) && covered;
	return sandbox_full;
}

void
tlw_caps_sandbox_decline(
	const gchar    *reason
){
	g_autofree gchar *msg = NULL;

	/* too late: a sandbox cannot be lifted once applied */
	if (caps_active || sandbox_state == TLW_SANDBOX_APPLIED) {
		caps_warn("sandbox_decline() after the sandbox was applied ignored; the program stays sandboxed");
		return;
	}
	if (sandbox_state == TLW_SANDBOX_DECLINED)
		return;
	sandbox_state = TLW_SANDBOX_DECLINED;

	/* one notice, unless the host or the user silenced it */
	if (caps_deferred == NULL || caps_inhibited || g_strcmp0(g_getenv("TLW_CAPS_QUIET"), "1") == 0)
		return;
	msg = g_strdup_printf("declined (%s); running without the sandbox", reason != NULL && *reason != '\0' ? reason : "no reason given");
	caps_warn(msg);
}

void
tlw_caps_inhibit(
	void
){
	caps_inhibited = TRUE;
}

gboolean
tlw_caps_active(
	void
){
	return caps_active;
}
