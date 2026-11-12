/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-caps.h - the capability sandbox a program's `main` applies at
 * startup (tallow 0.18).
 *
 * A program that declares capabilities (`uses fs("/tmp"), net;`) gets a
 * generated `main` that calls tlw_caps_apply() with its set before any
 * user code runs. The runtime turns the set into a Landlock ruleset
 * (filesystem paths, and TCP ports on kernels with Landlock ABI 4 or
 * newer) and a seccomp filter (no process execution without `exec`, no
 * internet sockets without `net`). Both are inherited by every thread
 * created later and by every child process, so the C the program renders
 * to, inline C included, runs inside the same sandbox.
 *
 * docs/language/capabilities.org describes the capabilities and the
 * baseline every sandboxed program keeps.
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_CAPS_H
#define TLW_CAPS_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_caps_apply:
 * @caps: (array zero-terminated=1): the granted capabilities, one per
 *   string: `fs`, `fs.read`, `fs.write` (each optionally `:PATH`), `net`,
 *   `net.connect`, `net.bind` (each optionally `:PORT`), `exec`
 *   (optionally `:PATH`), `gui`, `env`, `ffi`
 *
 * Confines the calling process to @caps: a Landlock domain for the
 * filesystem (and TCP ports from Landlock ABI 4) and a seccomp filter for
 * process execution and socket creation. Call it once, first thing in
 * `main`, before any thread starts. `env` and `ffi` are checked by the
 * compiler only and change nothing here.
 *
 * Parts the kernel cannot enforce (no Landlock, an old Landlock ABI, an
 * architecture without a seccomp table here) are skipped with one warning
 * on stderr each; the program then runs with what could be applied.
 * Setting `TLW_CAPS_DEBUG=1` in the environment prints every rule.
 *
 * Returns: %TRUE when the whole set was applied
 */
gboolean
tlw_caps_apply(
	const gchar *const    *caps
);

/**
 * tlw_caps_landlock_abi:
 *
 * The Landlock ABI version of the running kernel.
 *
 * Returns: the version (1 or more), or 0 when Landlock is unavailable
 */
gint
tlw_caps_landlock_abi(
	void
);

/**
 * tlw_caps_defer:
 * @caps: (array zero-terminated=1): the granted capabilities, as for
 *   tlw_caps_apply()
 *
 * Records @caps for a later tlw_caps_sandbox_apply() instead of applying
 * them now. The generated `main` of a program that declares
 * `uses sandbox(deferred);` calls this where it would otherwise call
 * tlw_caps_apply(), so the program can read its configuration first and
 * then apply the sandbox or decline it. The strings are copied.
 */
void
tlw_caps_defer(
	const gchar *const    *caps
);

/**
 * tlw_caps_sandbox_apply:
 *
 * Applies the set recorded by tlw_caps_defer() with tlw_caps_apply(): the
 * prelude's `sandbox_apply()`. Idempotent: later calls return what the
 * first one did. Refused (with a warning, returning %FALSE) after
 * tlw_caps_sandbox_decline(). Without a recorded set it changes nothing and
 * reports tlw_caps_active(). Honours tlw_caps_inhibit().
 *
 * Returns: %TRUE when the whole set was applied
 */
gboolean
tlw_caps_sandbox_apply(
	void
);

/**
 * tlw_caps_sandbox_decline:
 * @reason: why the program runs without its sandbox, for the notice
 *
 * Records that the program deliberately runs unsandboxed: the prelude's
 * `sandbox_decline(reason)`. Prints `tallow: sandbox: declined (REASON);
 * running without the sandbox` on stderr once, unless `TLW_CAPS_QUIET=1`
 * is set, no set was deferred, or tlw_caps_inhibit() was called. Later
 * tlw_caps_sandbox_apply() calls are refused. After the sandbox was
 * applied it changes nothing (a sandbox cannot be lifted) and warns.
 */
void
tlw_caps_sandbox_decline(
	const gchar    *reason
);

/**
 * tlw_caps_inhibit:
 *
 * Makes later tlw_caps_apply() calls in this process do nothing. For hosts
 * that run a program's `main` inside their own process (libtallow's
 * tallow_module_run_main()): a sandbox cannot be lifted once applied, so
 * it would confine the host for the rest of its life. Such programs are
 * still checked by the compiler; the host decides how to confine them.
 */
void
tlw_caps_inhibit(
	void
);

/**
 * tlw_caps_active:
 *
 * Whether tlw_caps_apply() confined this process.
 *
 * Returns: %TRUE inside a capability sandbox
 */
gboolean
tlw_caps_active(
	void
);

G_END_DECLS

#endif /* TLW_CAPS_H */
