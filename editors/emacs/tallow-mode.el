;;; tallow-mode.el --- Major mode for the Tallow language -*- lexical-binding: t; -*-

;; SPDX-License-Identifier: AGPL-3.0-or-later
;; Copyright (C) 2026 Zach Podbielniak

;; Author: Zach Podbielniak <z.podbielniak@gmail.com>
;; Maintainer: Zach Podbielniak <z.podbielniak@gmail.com>
;; Version: 0.33.0
;; Package-Requires: ((emacs "29.1"))
;; Keywords: languages, c, tools
;; URL: https://gitlab.com/zachpodbielniak/tallow

;; This program is free software: you can redistribute it and/or modify
;; it under the terms of the GNU Affero General Public License as
;; published by the Free Software Foundation, either version 3 of the
;; License, or (at your option) any later version.

;; This program is distributed in the hope that it will be useful,
;; but WITHOUT ANY WARRANTY; without even the implied warranty of
;; MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
;; GNU Affero General Public License for more details.

;; You should have received a copy of the GNU Affero General Public
;; License along with this program.  If not, see
;; <https://www.gnu.org/licenses/>.

;;; Commentary:

;; A major mode for Tallow (TALLOW: Tallow Ain't Like Lame Obsolete
;; Wrappers), the procedural language that renders down to gnu89 C on
;; GLib/GObject.  Files end in .tlw.
;;
;; It provides:
;; - syntax: /* ... */ comments, "..." strings with ${expr} and
;;   ${expr:spec} interpolation (a string inside an interpolation does
;;   not end the outer one), """heredocs""" and 'c' characters;
;; - font-lock for keywords, the ownership words own, borrow and move,
;;   pure, @attributes, the variants of a sum type ("| Name {...}"),
;;   "name :: signature" lines, interpolations, numbers, types and
;;   UPPER_CASE constants, for clients without semantic tokens;
;; - indentation that matches `tallow fmt': one tab (`tallow-indent-offset'
;;   columns) per level, where a line leaving brackets open opens one
;;   level however many it opened; a continuation line keeps the
;;   alignment it was given, and a fresh one is indented one level;
;; - imenu (functions, signatures, types, tests, constants);
;; - `compilation-mode' rules for the diagnostics of `tallow check',
;;   `tallow build' and `tallow test' (file:line:col: error[E0401]: ...,
;;   "assertion failed at file:line", contract violations);
;; - commands: `tallow-check', `tallow-test', `tallow-run',
;;   `tallow-format-buffer' and `run-tallow' (the REPL in a comint
;;   buffer);
;; - eglot registration of the language server ("tallow lsp"), when
;;   `tallow-register-with-eglot' is non-nil.
;;
;; Org source blocks written "#+begin_src tallow" use this mode for
;; fontification and C-c ' editing; ob-tallow.el runs them.

;;; Code:

(require 'rx)
(require 'compile)
(require 'comint)
(require 'seq)

(defgroup tallow nil
  "The Tallow programming language."
  :group 'languages
  :prefix "tallow-")

(defcustom tallow-program "tallow"
  "The tallow program: the compiler, its language server and its REPL.
A name looked up on the variable `exec-path', or an absolute file name."
  :type 'string
  :risky t
  :group 'tallow)

(defcustom tallow-indent-offset 4
  "Columns one level of indentation is, and the width of a tab.
`tallow fmt' indents with one tab per level, shown four columns wide."
  :type 'natnum
  :safe #'natnump
  :group 'tallow)

(defcustom tallow-register-with-eglot t
  "Non-nil means loading `tallow-mode' registers the server with eglot.
The entry added to `eglot-server-programs' maps `tallow-mode' to
the command line (`tallow-program' \"lsp\"), by default
\(\"tallow\" \"lsp\").  The server still starts only when eglot is
asked to manage a buffer, for example by `eglot-ensure' on
`tallow-mode-hook'."
  :type 'boolean
  :group 'tallow)

(defcustom tallow-check-arguments nil
  "Arguments `tallow-check' gives to \"tallow check\" before the file.
For example (\"-I\" \"src\").  Each element is one argument."
  :type '(repeat string)
  :risky t
  :group 'tallow)

(defcustom tallow-repl-arguments nil
  "Arguments `run-tallow' gives to \"tallow repl\".
For example (\"--max-steps\" \"10000000\" \"--sandbox\")."
  :type '(repeat string)
  :risky t
  :group 'tallow)

(defface tallow-ownership-face
  '((t :inherit font-lock-builtin-face :weight bold))
  "Face of the ownership words own, borrow and move."
  :group 'tallow)

(defface tallow-pure-face
  '((t :inherit font-lock-builtin-face :slant italic))
  "Face of the word pure (\"pure fn\")."
  :group 'tallow)

(defface tallow-variant-face
  '((t :inherit font-lock-constant-face))
  "Face of the variant names of a sum type."
  :group 'tallow)

(defface tallow-interpolation-face
  '((t :inherit default))
  "Face of the expression inside a string's \"${...}\"."
  :group 'tallow)

(defface tallow-interpolation-delimiter-face
  '((t :inherit font-lock-preprocessor-face))
  "Face of the \"${\", \"}\" and \":spec\" of an interpolation."
  :group 'tallow)

(defconst tallow-keywords
  '("module" "import" "as" "extern" "fn" "type" "struct" "let" "var" "return"
    "if" "else" "match" "while" "for" "in" "break" "continue" "inline" "is"
    "async" "await" "iface" "impl" "unsafe")
  "The reserved words of Tallow, except those with their own face.")

(defconst tallow-contextual-keywords
  '("ok" "err" "free" "prefix" "where" "otherwise" "test" "weak" "uses"
    "glob" "requires" "ensures" "decreases" "invariant" "from" "gir"
    "newtype")
  "Words that are keywords only in some places and stay usable as names.")

(defconst tallow-ownership-keywords '("own" "borrow" "move")
  "The ownership words of Tallow.")

(defconst tallow-constants '("true" "false" "none" "some" "result" "self")
  "Literal-like words of Tallow.")

(defconst tallow-builtin-functions
  '("panic" "exit" "assert" "fail" "block" "take" "replace" "print" "printerr")
  "Built-in and prelude functions shown as builtins.")

(defconst tallow-primitive-types
  '("i8" "i16" "i32" "i64" "u8" "u16" "u32" "u64" "int" "uint" "f32" "f64"
    "str" "bool" "char" "usize" "isize" "uuid")
  "The primitive type names of Tallow.")

(defconst tallow--ident (rx (any "A-Za-z_") (* (any "A-Za-z0-9_")))
  "A Tallow identifier.")

;;;; Syntax

(defvar tallow-mode-syntax-table
  (let ((table (make-syntax-table)))
    ;; /* ... */ comments, not nested; "//" is not a comment in Tallow
    (modify-syntax-entry ?/ ". 14" table)
    (modify-syntax-entry ?* ". 23" table)
    (modify-syntax-entry ?\n " " table)
    ;; strings; `tallow--syntax-propertize' turns the quotes of each
    ;; string and character literal into string fences, so a backslash
    ;; is punctuation here: outside literals it starts a lambda, \(x)
    (modify-syntax-entry ?\" "\"" table)
    (modify-syntax-entry ?' "." table)
    (modify-syntax-entry ?\\ "." table)
    ;; names are snake_case and PascalCase
    (modify-syntax-entry ?_ "_" table)
    ;; operators are punctuation
    (dolist (char '(?+ ?- ?= ?< ?> ?! ?& ?| ?^ ?~ ?% ?? ?: ?, ?. ?@ ?$ ?#))
      (modify-syntax-entry char "." table))
    table)
  "Syntax table of `tallow-mode'.")

(defun tallow--skip-char-literal ()
  "Skip the character literal at point (point is on its opening quote).
Return non-nil when there was one."
  (when (looking-at (rx "'" (or (seq "\\" (or (seq "x" (= 2 xdigit)) anychar))
                                (not (any "'\\\n")))
                        "'"))
    (goto-char (match-end 0))
    t))

(defun tallow--string-end (limit)
  "Return the position after the string literal that starts at point.
Point is on the opening quote of a \"...\" string or a \"\"\"heredoc\"\"\".
Interpolations \"${...}\" may hold strings, characters and braces of
their own; they are skipped whole.  Return nil when the string does
not end before LIMIT."
  (let ((heredoc (looking-at "\"\"\""))
        (end nil)
        (failed nil))
    (forward-char (if heredoc 3 1))
    (while (not (or end failed))
      (cond
       ((>= (point) limit) (setq failed t))
       ((eq (char-after) ?\\) (forward-char 2))
       ((and heredoc (looking-at "\"\"\"")) (setq end (+ (point) 3)))
       ((and (not heredoc) (eq (char-after) ?\")) (setq end (1+ (point))))
       ((looking-at "\\${")
        (forward-char 2)
        (unless (tallow--skip-interpolation limit)
          (setq failed t)))
       (t (forward-char 1))))
    (and end (min end limit))))

(defun tallow--skip-interpolation (limit)
  "Skip the inside of an interpolation; point is just after its \"${\".
Leave point after the closing \"}\" and return non-nil, or return
nil when it does not close before LIMIT."
  (let ((depth 0)
        (done nil)
        (failed nil))
    (while (not (or done failed))
      (cond
       ((>= (point) limit) (setq failed t))
       ((eq (char-after) ?\")
        (let ((e (tallow--string-end limit)))
          (if e (goto-char e) (setq failed t))))
       ((and (eq (char-after) ?') (tallow--skip-char-literal)))
       ((eq (char-after) ?{) (setq depth (1+ depth)) (forward-char 1))
       ((eq (char-after) ?})
        (forward-char 1)
        (if (zerop depth) (setq done t) (setq depth (1- depth))))
       (t (forward-char 1))))
    done))

(defun tallow--syntax-propertize (start end)
  "Mark the strings between START and END for the syntax machinery.
The opening and closing quote of each string become generic string
fences, so the quotes of strings nested inside its interpolations
and the inner quotes of a heredoc do not end it."
  (goto-char start)
  ;; a string that began before START is marked again from its start
  (let ((ppss (syntax-ppss start)))
    (when (and (nth 3 ppss) (eq (nth 3 ppss) t))
      (goto-char (nth 8 ppss))
      (remove-text-properties (point) start '(syntax-table nil))))
  (let ((limit (point-max)))
    (while (re-search-forward (rx (any "\"'")) end t)
      (let ((pos (match-beginning 0)))
        (goto-char pos)
        (let ((ppss (save-excursion (syntax-ppss pos))))
          (cond
           ;; in a comment, or a quote inside a character literal
           ((or (nth 4 ppss) (nth 3 ppss)) (forward-char 1))
           ((eq (char-after) ?')
            (if (not (tallow--skip-char-literal))
                (forward-char 1)
              (put-text-property pos (1+ pos) 'syntax-table (string-to-syntax "|"))
              (put-text-property (1- (point)) (point) 'syntax-table
                                 (string-to-syntax "|"))))
           (t
            (let ((e (tallow--string-end limit)))
              (put-text-property pos (1+ pos) 'syntax-table
                                 (string-to-syntax "|"))
              (if (null e)
                  (goto-char limit)
                (put-text-property (1- e) e 'syntax-table
                                   (string-to-syntax "|"))
                (goto-char e))))))))))

;;;; Font-lock

(defun tallow--match-interpolation (limit)
  "Find the next \"${...}\" inside a string before LIMIT.
Set the match data: group 1 the \"${\", group 2 the expression,
group 3 a \":spec\" (if any) and group 4 the closing \"}\"."
  (let ((found nil))
    (while (and (not found) (search-forward "${" limit t))
      (let ((open (match-beginning 0)))
        (when (and (nth 3 (save-excursion (syntax-ppss open)))
                   (not (eq (char-before open) ?\\)))
          (let ((expr-start (point)))
            (when (tallow--skip-interpolation (point-max))
              (let* ((close (1- (point)))
                     (spec (save-excursion
                             (tallow--interpolation-spec expr-start close))))
                (set-match-data
                 (list open (point)
                       open expr-start
                       expr-start (or spec close)
                       (or spec close) (if spec close (or spec close))
                       close (point)))
                (setq found t)))))))
    found))

(defun tallow--interpolation-spec (from to)
  "Return where the \":spec\" of the interpolation FROM..TO starts, or nil.
A spec is a \":\" at the interpolation's top level that is not part
of \"::\" and is followed by format characters only."
  (goto-char from)
  (let ((depth 0)
        (spec nil))
    (while (< (point) to)
      (cond
       ((eq (char-after) ?\")
        (goto-char (or (tallow--string-end to) to)))
       ((and (eq (char-after) ?') (tallow--skip-char-literal)))
       ((memq (char-after) '(?\( ?\[ ?{)) (setq depth (1+ depth)) (forward-char 1))
       ((memq (char-after) '(?\) ?\] ?})) (setq depth (1- depth)) (forward-char 1))
       ((and (zerop depth) (looking-at "::")) (forward-char 2))
       ((and (zerop depth) (eq (char-after) ?:)
             (save-excursion
               (forward-char 1)
               (looking-at (rx (* (any "<>^=+# 0-9.,_a-zA-Z%-")) "}"))))
        (setq spec (point))
        (goto-char to))
       (t (forward-char 1))))
    spec))

(defconst tallow-font-lock-keywords
  `(;; @attributes: @gtype, @prop, @changes(b), @specialize
    (,(rx "@" (any "a-z_") (* (any "a-z0-9_"))) 0 'font-lock-preprocessor-face)
    ;; pure
    (,(rx symbol-start "pure" symbol-end) 0 'tallow-pure-face)
    ;; own, borrow, move
    (,(rx symbol-start (regexp (regexp-opt tallow-ownership-keywords)) symbol-end)
     0 'tallow-ownership-face)
    ;; the reserved words
    (,(rx symbol-start (regexp (regexp-opt tallow-keywords)) symbol-end)
     0 'font-lock-keyword-face)
    ;; contextual words in their usual places: `requires x`, `test "name"`,
    ;; `ok v =>`, `where`, `uses fs`
    (,(rx line-start (* blank)
          (group (or "requires" "ensures" "decreases" "invariant" "where"
                     "otherwise" "uses" "test" "newtype"))
          symbol-end)
     1 'font-lock-keyword-face)
    (,(rx symbol-start (group (or "ok" "err")) (+ blank) (any "a-z_") (* (any "A-Za-z0-9_"))
          (* blank) "=>")
     1 'font-lock-keyword-face)
    (,(rx symbol-start (group (or "free" "prefix" "from" "weak" "glob")) symbol-end
          (+ blank) (any "\"A-Za-z_"))
     1 'font-lock-keyword-face)
    ;; literal-like words
    (,(rx symbol-start (regexp (regexp-opt tallow-constants)) symbol-end)
     0 'font-lock-constant-face)
    ;; the name a `fn` declares
    (,(rx symbol-start "fn" (+ blank) (group (any "A-Za-z_") (* (any "A-Za-z0-9_"))))
     1 'font-lock-function-name-face)
    ;; `name :: signature` and the clauses after it (`name(args) =`)
    (,(rx line-start (* (or "pure" "async" "unsafe") (+ blank))
          (group (any "a-z_") (* (any "A-Za-z0-9_"))) (* blank) "::" (not (any ":")))
     1 'font-lock-function-name-face)
    ;; the name a struct, type, iface, impl or extern type declares
    (,(rx symbol-start (or "struct" "type" "newtype" "iface") (+ blank)
          (group (any "A-Za-z_") (* (any "A-Za-z0-9_"))))
     1 'font-lock-type-face)
    ;; the variants of a sum type: `| Name {`, `| Name`, `= Name |`
    (,(rx (or "=" "|") (* blank)
          (group (any "A-Z") (* (any "A-Za-z0-9_")))
          (* blank) (or "{" "|" ";" line-end))
     1 'tallow-variant-face)
    ;; a variant in a match arm: `Name =>`, `Name { .. } =>`
    (,(rx symbol-start (group (any "A-Z") (* (any "A-Za-z0-9_")))
          (* blank) (or "=>" (seq "{" (* (not (any "{}\n"))) "}" (* blank) "=>")))
     1 'tallow-variant-face)
    ;; primitive types
    (,(rx symbol-start (regexp (regexp-opt tallow-primitive-types)) symbol-end)
     0 'font-lock-type-face)
    ;; UPPER_CASE constants
    (,(rx symbol-start (any "A-Z") (any "A-Z0-9_") (* (any "A-Z0-9_")) symbol-end)
     0 'font-lock-constant-face)
    ;; other PascalCase names are types (or variants: semantic tokens tell)
    (,(rx symbol-start (any "A-Z") (* (any "A-Za-z0-9_")) symbol-end)
     0 'font-lock-type-face)
    ;; builtins, then other calls
    (,(rx symbol-start (group (regexp (regexp-opt tallow-builtin-functions)))
          (* blank) "(")
     1 'font-lock-builtin-face)
    (,(rx symbol-start (group (any "a-z_") (* (any "A-Za-z0-9_"))) (* blank) "(")
     1 'font-lock-function-call-face)
    ;; numbers: 42 1_000 0xff 0b1010 0o17 3.5 1e9 2.5e-3 and unit suffixes
    (,(rx symbol-start
          (or (seq "0x" (+ (any "0-9a-fA-F_")))
              (seq "0b" (+ (any "01_")))
              (seq "0o" (+ (any "0-7_")))
              (seq (+ digit) (* (any "0-9_"))
                   (? "." (+ digit) (* (any "0-9_")))
                   (? (any "eE") (? (any "+-")) (+ digit))))
          (? (any "a-z_") (* (any "a-z0-9_")))
          symbol-end)
     0 'font-lock-number-face)
    ;; ${expr:spec} inside strings
    (tallow--match-interpolation
     (1 'tallow-interpolation-delimiter-face t)
     (2 'tallow-interpolation-face t)
     (3 'tallow-interpolation-delimiter-face t t)
     (4 'tallow-interpolation-delimiter-face t)))
  "Font-lock rules of `tallow-mode', for clients without semantic tokens.")

;;;; Indentation

(defun tallow--subject ()
  "Return where the code that lays out the current line starts.
That is its indentation, except on a line that starts with a comment:
`tallow fmt' lays it out as the code after the comment (a comment
between two \"| Variant\" lines sits with them)."
  (save-excursion
    (back-to-indentation)
    (if (not (looking-at (rx "/*")))
        (point)
      (forward-comment (buffer-size))
      (if (eobp) (save-excursion (back-to-indentation) (point)) (point)))))

(defun tallow--line-closers (&optional pos)
  "Return the number of closing brackets at POS (or the indentation)."
  (save-excursion
    (if pos (goto-char pos) (back-to-indentation))
    (let ((n 0))
      (while (memq (char-after) '(?\) ?\] ?}))
        (setq n (1+ n))
        (forward-char 1)
        (skip-chars-forward " \t"))
      n)))

(defun tallow--groups (opens)
  "Group the open bracket positions OPENS (outermost first) into levels.
Return a list of levels, outermost first; each is the list of its
bracket positions, oldest first.  Brackets opened on one line are one
level; a line that starts by closing part of a level and opens
brackets again (\"}, \\(y) {\" between two lambda arguments) adds its
brackets to that level, as `tallow fmt' does."
  (let ((groups nil))
    (dolist (pos opens)
      (let* ((bol (save-excursion (goto-char pos) (line-beginning-position)))
             (last (car groups))
             (last-bol (and last (save-excursion
                                   (goto-char (car (last last)))
                                   (line-beginning-position)))))
        (cond
         ((and last (= bol last-bol))
          (setcar groups (append last (list pos))))
         ((and last (tallow--rejoins-p bol last))
          (setcar groups (append last (list pos))))
         (t (push (list pos) groups)))))
    (nreverse groups)))

(defun tallow--rejoins-p (bol group)
  "Return non-nil when the line at BOL rejoins GROUP.
That line starts with a closer whose opener is one of GROUP's lines."
  (save-excursion
    (goto-char bol)
    (skip-chars-forward " \t")
    (when (memq (char-after) '(?\) ?\] ?}))
      (let ((opener (nth 1 (syntax-ppss (point)))))
        (and opener
             (let ((obol (progn (goto-char opener) (line-beginning-position))))
               (seq-some (lambda (p)
                           (= obol (save-excursion (goto-char p)
                                                   (line-beginning-position))))
                         group)))))))

(defun tallow--group-line-starts-with-bar-p (group)
  "Return non-nil when the first line of level GROUP starts with \"|\"."
  (save-excursion
    (goto-char (car group))
    (back-to-indentation)
    (eq (char-after) ?|)))

(defun tallow--extra (groups)
  "Return the alignment the innermost of GROUPS carries for its lines.
A level opened by a \"| Variant {\" line keeps that line's alignment
past its tabs for the lines inside (and inner levels inherit it)."
  (let ((extra 0)
        (depth 0))
    (dolist (g groups)
      (when (tallow--group-line-starts-with-bar-p g)
        (setq extra (- (save-excursion (goto-char (car g)) (current-indentation))
                       (* depth tallow-indent-offset))))
      (setq depth (1+ depth)))
    (max extra 0)))

(defun tallow--previous-code-end ()
  "Return the last character of the code line before the current one.
Blank lines and lines that hold only a comment are skipped; nil at
the start of the buffer."
  (save-excursion
    (let ((found nil))
      (while (and (not found) (zerop (forward-line -1)))
        (end-of-line)
        (let ((comment (nth 8 (syntax-ppss))))
          (when (and comment (nth 4 (syntax-ppss)))
            (goto-char comment)))
        (skip-chars-backward " \t")
        (unless (bolp)
          ;; a line that is all comment
          (let ((c (char-before)))
            (if (and (eq c ?/) (eq (char-before (1- (point))) ?*))
                (progn
                  (goto-char (nth 8 (syntax-ppss (- (point) 2))))
                  (skip-chars-backward " \t")
                  (unless (bolp) (setq found (char-before))))
              (setq found c)))))
      found)))

(defun tallow--inline-body-p (open)
  "Return non-nil when the brace at OPEN begins an inline block's body.
Inside an `inline c' (or lua, bash) body the text is not Tallow."
  (save-excursion
    (goto-char open)
    (and (eq (char-after) ?{)
         (re-search-backward (rx symbol-start "inline" (+ blank) (any "a-z")) (line-beginning-position) t))))

(defvar tallow--kept-base nil
  "Set by `tallow-indentation' when it keeps a continuation's alignment.
The value is the level's column; the whitespace past it stays as
written, as `tallow fmt' leaves it.")

(defun tallow-indentation ()
  "Return the column the current line of Tallow should be indented to.
Nil means: leave the line as it is (inside a string, a comment, or
the body of an inline block)."
  (save-excursion
    (back-to-indentation)
    (let* ((ppss (syntax-ppss))
           (opens (nth 9 ppss)))
      (cond
       ((nth 8 ppss) nil)
       ;; inside `inline c (...) { ... }': copied as written, except the
       ;; line that starts with the block's closing brace
       ((and opens (seq-some #'tallow--inline-body-p opens)
             (not (and (eq (char-after) ?})
                       (tallow--inline-body-p (car (last opens))))))
        nil)
       (t
        (let* ((subject (tallow--subject))
               (closers (tallow--line-closers))
               (groups (tallow--groups opens))
               (closed (last opens closers))
               ;; the levels the leading closers touch
               (touched (seq-count (lambda (g) (seq-some (lambda (p) (memq p closed)) g))
                                   groups))
               (depth (- (length groups) touched))
               (kept (if (> touched 0)
                         (seq-take groups (1+ depth))
                       groups))
               (base (+ (* depth tallow-indent-offset) (tallow--extra kept)))
               (prev (tallow--previous-code-end))
               (first (char-after subject))
               ;; `tallow fmt' keeps the alignment of a continuation line:
               ;; the previous line did not end a statement or open a
               ;; block, or this one starts with an operator
               (continues (and prev
                               (or (and (not (memq prev '(?{ ?} ?\;)))
                                        (zerop closers))
                                   (memq first '(?| ?& ?. ??))))))
          (cond
           ((not continues) base)
           ((> (current-indentation) base)
            (setq tallow--kept-base base)
            (current-indentation))
           ;; a fresh continuation: an operand after an operator, a
           ;; `| Variant', a contract clause
           ((or (memq first '(?| ?& ??))
                ;; an operand after an operator, in a block (inside
                ;; brackets the level already indents it), when the
                ;; operator's line opened no level
                (and (memq prev '(?= ?+ ?- ?* ?/ ?% ?& ?| ?^ ?! ?:))
                     (or (null opens) (eq (char-after (car (last opens))) ?{))
                     (= (length opens)
                        (save-excursion
                          (forward-line -1)
                          (length (nth 9 (syntax-ppss (line-beginning-position)))))))
                (save-excursion
                  (goto-char subject)
                  (looking-at (rx (or "requires" "ensures" "decreases" "invariant"
                                      "where" "otherwise")
                                  symbol-end))))
            (+ base tallow-indent-offset))
           (t base))))))))

(defun tallow--whitespace (column)
  "Return the whitespace that indents to COLUMN: tabs, then spaces."
  (if indent-tabs-mode
      (concat (make-string (/ column tab-width) ?\t)
              (make-string (% column tab-width) ?\s))
    (make-string column ?\s)))

(defun tallow--indentation-string (column)
  "Return the text of the indentation the current line should have.
COLUMN is from `tallow-indentation'; when it kept a continuation's
alignment, the whitespace past the level's column is kept as written."
  (if (null tallow--kept-base)
      (tallow--whitespace column)
    (save-excursion
      (beginning-of-line)
      (let ((cols 0))
        (while (and (< cols tallow--kept-base) (memq (char-after) '(?\s ?\t)))
          (setq cols (if (eq (char-after) ?\t)
                         (+ cols (- tab-width (% cols tab-width)))
                       (1+ cols)))
          (forward-char 1))
        (concat (tallow--whitespace (min cols tallow--kept-base))
                (make-string (max 0 (- cols tallow--kept-base)) ?\s)
                (buffer-substring-no-properties
                 (point) (progn (skip-chars-forward " \t") (point))))))))

(defun tallow-indent-line ()
  "Indent the current line of Tallow according to `tallow-indentation'.
The indentation is one tab per level (`indent-tabs-mode'), and on a
continuation line that keeps its alignment the whitespace past its
level stays as written, as `tallow fmt' does.  Point stays at the
same place relative to the text, or moves to the indentation when it
was inside it."
  (interactive)
  (let* ((tallow--kept-base nil)
         (column (tallow-indentation))
         (offset (- (point-max) (point))))
    (when column
      (let ((want (tallow--indentation-string column))
            (have (buffer-substring-no-properties
                   (line-beginning-position)
                   (save-excursion (back-to-indentation) (point)))))
        (unless (string= want have)
          (save-excursion
            (beginning-of-line)
            (delete-region (point) (progn (skip-chars-forward " \t") (point)))
            (insert want)))))
    (if (< (current-column) (current-indentation))
        (back-to-indentation)
      (when (> (- (point-max) offset) (point))
        (goto-char (- (point-max) offset))))))

;;;; Imenu

(defconst tallow-imenu-generic-expression
  `(("Tests" ,(rx line-start (* blank) "test" (+ blank) "\"" (group (+ (not (any "\"\n")))) "\"") 1)
    ("Constants" ,(rx line-start "let" (+ blank) (group (any "A-Za-z_") (* (any "A-Za-z0-9_")))) 1)
    ("Signatures" ,(rx line-start (* (or "pure" "async" "unsafe") (+ blank))
                       (group (any "a-z_") (* (any "A-Za-z0-9_"))) (* blank) "::" (not (any ":")))
     1)
    ("Types" ,(rx line-start (* blank) (? "@" (+ (any "a-z_(),| ")) (+ space))
                  (? "extern" (+ blank))
                  (or "struct" "type" "newtype" "iface") (+ blank)
                  (group (any "A-Za-z_") (* (any "A-Za-z0-9_"))))
     1)
    (nil ,(rx line-start (* blank) (* (or "pure" "async" "unsafe" "extern") (+ blank))
              "fn" (+ blank) (group (any "A-Za-z_") (* (any "A-Za-z0-9_"))))
         1))
  "Imenu entries of `tallow-mode': functions at the top, then the groups.")

;;;; Compilation

(defconst tallow-compilation-error-regexp-alist-alist
  `((tallow
     ,(rx line-start (group (+ (not (any " \t\n:"))) ".tlw") ":"
          (group (+ digit)) ":" (group (+ digit)) ": "
          (or "error" (group "note")))
     1 2 3 (nil . 4))
    (tallow-test
     ,(rx "assertion failed at "
          (group (+ (not (any " \t\n:"))) ".tlw") ":" (group (+ digit)))
     1 2 nil 2)
    (tallow-contract
     ,(rx "tallow: contract violated: " (* nonl) "("
          (group (+ (not (any " \t\n:()"))) ".tlw") ":" (group (+ digit)) ")")
     1 2 nil 2))
  "Rules for the diagnostics of `tallow check', `tallow build' and `tallow test'.
They are added to `compilation-error-regexp-alist-alist' (and their
names to `compilation-error-regexp-alist') when `tallow-mode' loads:
\"file.tlw:3:9: error[E0401]: ...\" and its notes, \"# assertion
failed at file.tlw:4\" from a test, and \"tallow: contract violated:
... (file.tlw:2)\".")

(dolist (entry tallow-compilation-error-regexp-alist-alist)
  (setf (alist-get (car entry) compilation-error-regexp-alist-alist) (cdr entry))
  (add-to-list 'compilation-error-regexp-alist (car entry)))

(defun tallow--command (&rest args)
  "Return a shell command running `tallow-program' with ARGS, quoted."
  (mapconcat #'shell-quote-argument (cons tallow-program (flatten-list args)) " "))

(defun tallow-check ()
  "Type-check the current file with \"tallow check\" in `compilation-mode'."
  (interactive)
  (unless buffer-file-name
    (user-error "The buffer visits no file"))
  (save-buffer)
  (compile (tallow--command "check" tallow-check-arguments
                            (file-local-name buffer-file-name))))

(defun tallow-test (&optional path)
  "Run the test blocks of the current file (or PATH) with \"tallow test\".
With a prefix argument, ask for the file or directory."
  (interactive
   (list (when current-prefix-arg
           (read-file-name "Test file or directory: "))))
  (let ((target (or path buffer-file-name)))
    (unless target
      (user-error "The buffer visits no file"))
    (when (and buffer-file-name (buffer-modified-p))
      (save-buffer))
    (compile (tallow--command "test" tallow-check-arguments
                              (file-local-name (expand-file-name target))))))

(defun tallow-run (&optional suet)
  "Run the current file with \"tallow run\"; with SUET, on the bytecode VM.
Interactively, SUET is the prefix argument."
  (interactive "P")
  (unless buffer-file-name
    (user-error "The buffer visits no file"))
  (save-buffer)
  (compile (tallow--command "run" (when suet "--backend=suet")
                            (file-local-name buffer-file-name))))

(defun tallow-format-buffer ()
  "Replace the buffer's text with its \"tallow fmt\" layout.
The text goes through a temporary file, so an unsaved buffer can be
formatted; point stays on the same line."
  (interactive)
  (let ((file (make-temp-file "tallow-fmt-" nil ".tlw"))
        (out (generate-new-buffer " *tallow-fmt*"))
        (line (line-number-at-pos))
        (column (current-column)))
    (unwind-protect
        (progn
          (write-region nil nil file nil 'silent)
          (let ((status (call-process tallow-program nil (list out nil) nil "fmt" file)))
            (unless (eql status 0)
              (user-error "Formatting with tallow fmt failed (status %s)" status)))
          (unless (string= (with-current-buffer out (buffer-string)) (buffer-string))
            ;; obsolete from Emacs 31, whose replacement has another
            ;; signature in the Emacs 29 and 30 this file supports
            (with-suppressed-warnings ((obsolete replace-buffer-contents))
              (replace-buffer-contents out))
            (goto-char (point-min))
            (forward-line (1- line))
            (move-to-column column)))
      (kill-buffer out)
      (delete-file file))))

;;;; REPL

(defvar tallow-repl-buffer-name "*tallow*"
  "The name of the buffer `run-tallow' starts the REPL in.")

(define-derived-mode tallow-repl-mode comint-mode "Tallow-REPL"
  "Major mode of the Tallow REPL buffer started by `run-tallow'."
  :syntax-table tallow-mode-syntax-table
  :group 'tallow
  (setq-local comint-prompt-regexp (rx line-start (or "suet> " "....> ")))
  (setq-local comint-prompt-read-only t)
  (setq-local font-lock-defaults '(tallow-font-lock-keywords)))

;;;###autoload
(defun run-tallow ()
  "Start \"tallow repl\" (on suet, the bytecode VM) in a comint buffer.
Its arguments are `tallow-repl-arguments'."
  (interactive)
  (let ((buffer (apply #'make-comint-in-buffer "tallow" tallow-repl-buffer-name
                       tallow-program nil "repl" tallow-repl-arguments)))
    (with-current-buffer buffer
      (unless (derived-mode-p 'tallow-repl-mode)
        (tallow-repl-mode)))
    (pop-to-buffer buffer)))

(defun tallow-send-region (start end)
  "Send the text between START and END to the `run-tallow' REPL."
  (interactive "r")
  (let ((proc (get-buffer-process tallow-repl-buffer-name)))
    (unless proc
      (user-error "No Tallow REPL: start one with M-x run-tallow"))
    (comint-send-string proc (concat (string-trim-right
                                      (buffer-substring-no-properties start end))
                                     "\n\n"))))

;;;; The mode

(defvar tallow-mode-map
  (let ((map (make-sparse-keymap)))
    (define-key map (kbd "C-c C-c") #'tallow-check)
    (define-key map (kbd "C-c C-t") #'tallow-test)
    (define-key map (kbd "C-c C-r") #'tallow-run)
    (define-key map (kbd "C-c C-f") #'tallow-format-buffer)
    (define-key map (kbd "C-c C-z") #'run-tallow)
    (define-key map (kbd "C-c C-e") #'tallow-send-region)
    map)
  "Keymap of `tallow-mode'.")

;;;###autoload
(define-derived-mode tallow-mode prog-mode "Tallow"
  "Major mode for Tallow source files (.tlw).

\\{tallow-mode-map}"
  :syntax-table tallow-mode-syntax-table
  :group 'tallow
  (setq-local comment-start "/* ")
  (setq-local comment-end " */")
  (setq-local comment-start-skip (rx "/*" (* "*") (* blank)))
  (setq-local comment-end-skip (rx (* blank) (+ "*") "/"))
  (setq-local comment-multi-line t)
  (setq-local syntax-propertize-function #'tallow--syntax-propertize)
  (setq-local parse-sexp-lookup-properties t)
  (setq-local font-lock-defaults '(tallow-font-lock-keywords))
  (setq-local font-lock-multiline t)
  (setq-local indent-line-function #'tallow-indent-line)
  (setq-local electric-indent-chars (append '(?\} ?\) ?\] ?|) electric-indent-chars))
  (setq-local indent-tabs-mode t)
  (setq-local tab-width tallow-indent-offset)
  (setq-local imenu-generic-expression tallow-imenu-generic-expression)
  (setq-local imenu-case-fold-search nil)
  (setq-local compile-command (if buffer-file-name
                                  (tallow--command "check" (file-local-name buffer-file-name))
                                (tallow--command "check"))))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.tlw\\'" . tallow-mode))

;;;###autoload
(add-to-list 'interpreter-mode-alist '("tallow" . tallow-mode))

;;;; eglot

(defvar eglot-server-programs)

(defun tallow--register-with-eglot ()
  "Add `tallow-mode' to `eglot-server-programs' unless it is there already.
The entry is (tallow-mode . (`tallow-program' \"lsp\"))."
  (when (and tallow-register-with-eglot
             (not (assq 'tallow-mode eglot-server-programs)))
    (add-to-list 'eglot-server-programs
                 (cons 'tallow-mode (list tallow-program "lsp")))))

(with-eval-after-load 'eglot
  (tallow--register-with-eglot))

(provide 'tallow-mode)

;;; tallow-mode.el ends here
