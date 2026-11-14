;;; ob-tallow.el --- Org Babel functions for Tallow -*- lexical-binding: t; -*-

;; SPDX-License-Identifier: AGPL-3.0-or-later
;; Copyright (C) 2026 Zach Podbielniak

;; Author: Zach Podbielniak <z.podbielniak@gmail.com>
;; Maintainer: Zach Podbielniak <z.podbielniak@gmail.com>
;; Version: 0.33.0
;; Package-Requires: ((emacs "29.1") (org "9.6"))
;; Keywords: languages, org, babel, tools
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

;; Run Tallow source blocks in Org with "tallow run --backend=suet",
;; on suet, the bytecode VM: no C compiler, and the run is sandboxed
;; by the same driver as "tallow run --backend=suet".
;;
;;   #+begin_src tallow :var n=5
;;   fn square(x: i64) -> i64 = x * x;
;;
;;   let total = square(n) + 1;
;;   total
;;   #+end_src
;;
;;   #+RESULTS:
;;   : 26
;;
;; A block that defines `fn main' is run as it is.  Otherwise its items
;; (fn, struct, type, import, extern, iface, impl, @attributes, test
;; blocks, "name :: signature" with their clauses) stay at the top
;; level and every other line goes into a generated `fn main()'.
;;
;; Results: with :results output, what the program printed.  With
;; :results value (Org's default), the value of the block's last line
;; when it is an expression (no ";" and not a statement), printed
;; through "${...}", so it must be a type that interpolates (numbers,
;; bool, str, ...); a block that ends in a statement gives what it
;; printed instead.
;;
;; Header arguments:
;;   :var NAME=VALUE   a number, text or list becomes `let NAME = ...;'
;;                     at the start of main (a list of numbers or texts
;;                     is an array, an Org table an array of arrays)
;;   :backend B        suet (the default) or c (built with gcc)
;;   :flags "..."      further tallow options (--sandbox, --max-steps N,
;;                     --allow fs.read:/tmp, -I DIR, ...)
;;   :args "..."       arguments of the program (args[1], ...)
;;   :main no          never wrap the block in a main
;;   :error            show a failure as the result instead of
;;                     signalling it
;;
;; Setup:
;;
;;   (require 'ob-tallow)
;;   (add-to-list 'org-babel-load-languages '(tallow . t))
;;
;; or let `org-babel-do-load-languages' load it.  See
;; docs/getting-started/emacs.org in the tallow sources.

;;; Code:

(require 'cl-lib)
(require 'ob)
(require 'ob-eval)
(require 'org-macs)
(require 'tallow-mode)

(defgroup ob-tallow nil
  "Org Babel support for Tallow."
  :group 'org-babel
  :group 'tallow
  :prefix "ob-tallow-")

(defcustom ob-tallow-program nil
  "The tallow program that runs Tallow source blocks.
Nil means `tallow-program'.  A name looked up on the variable
`exec-path' (on the remote host when the block's directory is
remote), or an absolute file name."
  :type '(choice (const :tag "tallow-program" nil) string)
  :risky t
  :group 'ob-tallow)

(defcustom ob-tallow-default-backend "suet"
  "The backend blocks run on when they give no :backend.
\"suet\", the bytecode VM (no C compiler needed), or \"c\", the program
built with gcc and cached."
  :type '(choice (const "suet") (const "c"))
  :group 'ob-tallow)

(defcustom ob-tallow-default-flags nil
  "Options given to every tallow run, before the block's own :flags.
For example (\"--max-steps\" \"100000000\") or (\"--sandbox\")."
  :type '(repeat string)
  :risky t
  :group 'ob-tallow)

(defvar org-babel-default-header-args:tallow '()
  "Default header arguments of Tallow source blocks.")

(defconst org-babel-header-args:tallow
  '((backend . ((suet c)))
    (flags . :any)
    (args . :any)
    (main . ((yes no)))
    (error . :any))
  "The header arguments of Tallow source blocks.")

(add-to-list 'org-babel-tangle-lang-exts '("tallow" . "tlw"))

(with-eval-after-load 'org-src
  (defvar org-src-lang-modes)
  (add-to-list 'org-src-lang-modes '("tallow" . tallow)))

(defconst ob-tallow--value-mark "@@ob-tallow-value@@"
  "What the program prints before the value of the block's last line.")

;;;; Values

(defun ob-tallow--string-literal (text)
  "Return TEXT as a Tallow string literal."
  (concat "\""
          (replace-regexp-in-string
           (rx (any "\"\\$\n\t"))
           (lambda (c)
             (pcase c
               ("\n" "\\n")
               ("\t" "\\t")
               (_ (concat "\\" c))))
           text t t)
          "\""))

(defun ob-tallow--literal (value)
  "Return VALUE (an Org Babel variable) as a Tallow expression.
Numbers stay numbers, text becomes a string, a list an array and an
Org table an array of rows (horizontal rules dropped)."
  (cond
   ((integerp value) (number-to-string value))
   ((floatp value) (let ((s (number-to-string value)))
                     (if (string-match-p (rx (any ".e")) s) s (concat s ".0"))))
   ((stringp value) (ob-tallow--string-literal value))
   ((null value) "\"\"")
   ((eq value t) "true")
   ((listp value)
    (concat "[" (mapconcat #'ob-tallow--literal (delq 'hline (copy-sequence value)) ", ")
            "]"))
   (t (ob-tallow--string-literal (format "%s" value)))))

(defun ob-tallow--var-lines (params)
  "Return the `let' lines of the :var arguments in PARAMS."
  (mapcar (lambda (pair)
            (format "let %s = %s;" (car pair) (ob-tallow--literal (cdr pair))))
          (org-babel--get-vars params)))

;;;; Splitting a block into items and main's statements

(defconst ob-tallow--item-start
  (rx line-start
      (or (seq (* (or "pure" "async" "unsafe") (+ blank))
               (or "fn" "struct" "type" "import" "extern" "iface" "impl" "module" "uses")
               symbol-end)
          (seq "test" (+ blank) "\"")
          (seq "@" (any "a-z"))
          (seq (* (or "pure" "async" "unsafe") (+ blank))
               (any "a-z_") (* (any "A-Za-z0-9_")) (* blank) "::" (not (any ":")))))
  "A line that begins an item when it starts at column 0 in a block.")

(defun ob-tallow--has-main-p (body)
  "Return non-nil when BODY defines `fn main' itself."
  (string-match-p (rx line-start (* blank) "fn" (+ blank) "main" (* blank) "(") body))

(defun ob-tallow--split (body)
  "Split BODY into (ITEMS . STATEMENTS), each a list of source chunks.
An item starts at column 0 with a word that begins one; it ends where
its brackets close on a line ending in \";\" or \"}\" (a signature
runs to the next blank line, taking its clauses).  The rest are
statements, kept in order."
  (with-temp-buffer
    (tallow-mode)
    (insert body)
    (goto-char (point-min))
    (let ((items nil)
          (stmts nil))
      (while (not (eobp))
        (let ((start (point)))
          (if (and (looking-at ob-tallow--item-start)
                   (zerop (car (syntax-ppss))))
              (let ((signature (looking-at (rx (* (or "pure" "async" "unsafe") (+ blank))
                                               (any "a-z_") (* (any "A-Za-z0-9_"))
                                               (* blank) "::" (not (any ":")))))
                    (done nil))
                (while (not done)
                  (end-of-line)
                  (let* ((ppss (syntax-ppss))
                         (closed (and (zerop (car ppss)) (not (nth 3 ppss)) (not (nth 4 ppss))))
                         (last (save-excursion
                                 (skip-chars-backward " \t")
                                 (char-before))))
                    (cond
                     ((eobp) (setq done t))
                     ((and signature
                           (save-excursion (forward-line 1)
                                           (looking-at-p (rx (* blank) line-end))))
                      (setq done t))
                     ((and (not signature) closed (memq last '(?\; ?})))
                      (setq done t))))
                  (forward-line 1))
                (push (buffer-substring-no-properties start (point)) items))
            ;; a statement line (or the lines of one statement)
            (forward-line 1)
            (while (and (not (eobp))
                        (let ((ppss (syntax-ppss)))
                          (or (> (car ppss) 0) (nth 3 ppss) (nth 4 ppss))))
              (forward-line 1))
            (push (buffer-substring-no-properties start (point)) stmts))))
      (cons (nreverse items) (nreverse stmts)))))

(defconst ob-tallow--statement-words
  '("let" "var" "return" "if" "while" "for" "match" "break" "continue"
    "print" "printerr" "write" "write_err" "exit" "panic" "assert" "fail")
  "Words that begin a line that is a statement, not a value to print.
`match' is here because a match statement is usual at the end; a
block that wants a match's value can end in it inside \"${...}\".")

(defun ob-tallow--value-line-p (line)
  "Return non-nil when LINE is an expression whose value can be printed."
  (let ((text (string-trim line)))
    (and (not (string-empty-p text))
         (not (string-suffix-p ";" text))
         (not (string-suffix-p "}" text))
         (not (string-prefix-p "/*" text))
         (not (string-match-p
               (rx-to-string `(seq line-start (or ,@ob-tallow--statement-words)
                                   symbol-end))
               text)))))

(defun ob-tallow--program (body params)
  "Return the program that runs BODY with PARAMS, and whether it prints a value.
The result is (TEXT . VALUE-P)."
  (let* ((vars (ob-tallow--var-lines params))
         (results (cdr (assq :result-params params)))
         (want-value (not (member "output" results)))
         (wrap (not (or (equal (cdr (assq :main params)) "no")
                        (ob-tallow--has-main-p body)))))
    (if (not wrap)
        ;; the block's own main: the variables go first in its body
        (cons (if (and vars (ob-tallow--has-main-p body))
                  (replace-regexp-in-string
                   (rx line-start (group (* blank) "fn" (+ blank) "main" (* blank) "("
                                         (* (not (any "{"))) "{")
                       (* blank) "\n")
                   (lambda (m)
                     (concat (match-string 1 m) "\n"
                             (mapconcat (lambda (v) (concat "\t" v "\n")) vars "")))
                   body t t)
                body)
              nil)
      (let* ((parts (ob-tallow--split body))
             (items (car parts))
             (stmts (cdr parts))
             (last (car (last (cl-remove-if (lambda (s) (string-blank-p s)) stmts))))
             (value (and want-value last (ob-tallow--value-line-p last))))
        (when value
          (setq stmts (append (butlast (cl-remove-if #'string-blank-p stmts))
                              (list (format "print(\"%s${%s}\");"
                                            ob-tallow--value-mark
                                            (string-trim last))))))
        (cons (concat (mapconcat #'string-trim-right items "\n\n")
                      (if items "\n\n" "")
                      "fn main() {\n"
                      (mapconcat (lambda (line) (concat "\t" line "\n")) vars "")
                      (mapconcat (lambda (chunk)
                                   (mapconcat (lambda (line)
                                                (if (string-empty-p line) "" (concat "\t" line)))
                                              (split-string (string-trim-right chunk) "\n")
                                              "\n"))
                                 (cl-remove-if #'string-blank-p stmts) "\n")
                      "\n}\n")
              value)))))

;;;; Running

(defun ob-tallow--program-name ()
  "Return the tallow program blocks run."
  (or ob-tallow-program tallow-program))

(defun ob-tallow--words (params key)
  "Return the value of header argument KEY in PARAMS as a list of words.
Quoting works as in a shell (`split-string-and-unquote')."
  (let ((v (cdr (assq key params))))
    (cond
     ((null v) nil)
     ((listp v) (mapcar (lambda (x) (format "%s" x)) v))
     (t (split-string-and-unquote (format "%s" v))))))

(defun ob-tallow--run (file params)
  "Run the program FILE with PARAMS; return (EXIT STDOUT STDERR)."
  (let* ((backend (format "%s" (or (cdr (assq :backend params)) ob-tallow-default-backend)))
         (arguments (append (list "run")
                            (pcase backend
                              ("suet" (list "--backend=suet"))
                              ("c" nil)
                              (_ (user-error "Unknown :backend %s (suet or c)" backend)))
                            ob-tallow-default-flags
                            (ob-tallow--words params :flags)
                            (list (file-local-name file))
                            (ob-tallow--words params :args)))
         (stderr-file (make-nearby-temp-file "ob-tallow-stderr-"))
         (coding-system-for-read 'utf-8)
         (coding-system-for-write 'utf-8))
    (unwind-protect
        (with-temp-buffer
          (let ((exit (apply #'process-file (ob-tallow--program-name) nil
                             (list t stderr-file) nil arguments)))
            (list exit
                  (buffer-string)
                  (with-temp-buffer
                    (insert-file-contents stderr-file)
                    (buffer-string)))))
      (delete-file stderr-file))))

(defun ob-tallow--result (text params)
  "Return TEXT, a program's output, as the result PARAMS ask for."
  (org-babel-result-cond (cdr (assq :result-params params))
    text
    (let ((trimmed (string-trim-right text "\n")))
      (if (string-match-p "\n" trimmed)
          trimmed
        (org-babel-read trimmed t)))))

;;;; Org Babel entry points

(defun org-babel-expand-body:tallow (body params &optional _processed-params)
  "Return the program BODY runs as with PARAMS."
  (car (ob-tallow--program body params)))

(defun org-babel-execute:tallow (body params)
  "Run the Tallow BODY with the header arguments PARAMS.
The program runs with \"tallow run --backend=suet\" (or :backend c).
A failure shows tallow's message in the Org Babel error buffer and
signals an error, unless the block has :error, which makes the
message the result."
  (let ((session (cdr (assq :session params))))
    (when (and session (not (equal session "none")))
      (user-error "Tallow blocks do not support sessions")))
  (let* ((program (ob-tallow--program body params))
         (file (make-nearby-temp-file "ob_tallow_" nil ".tlw")))
    (unwind-protect
        (progn
          (let ((coding-system-for-write 'utf-8))
            (with-temp-file file
              (insert (car program))))
          (let* ((run (ob-tallow--run file params))
                 (exit (nth 0 run))
                 (stdout (nth 1 run))
                 (stderr (nth 2 run)))
            (cond
             ((not (eql exit 0))
              (if (assq :error params)
                  (string-trim-right (concat stdout stderr))
                (org-babel-eval-error-notify exit stderr)
                (user-error "Tallow block failed (tallow exit status %s): %s" exit
                            (car (split-string (string-trim stderr) "\n")))))
             ((cdr program)
              (let ((at (string-search ob-tallow--value-mark stdout)))
                (ob-tallow--result
                 (if at (substring stdout (+ at (length ob-tallow--value-mark))) stdout)
                 params)))
             (t (ob-tallow--result stdout params)))))
      (delete-file file))))

(defun org-babel-prep-session:tallow (_session _params)
  "Signal that Tallow blocks have no sessions."
  (user-error "Tallow blocks do not support sessions"))

(provide 'ob-tallow)

;;; ob-tallow.el ends here
