;;; tallow-mode-test.el --- ERT tests for tallow-mode -*- lexical-binding: t; -*-

;; SPDX-License-Identifier: AGPL-3.0-or-later
;; Copyright (C) 2026 Zach Podbielniak

;;; Commentary:

;; Run from the repository's top directory, after "make":
;;
;;   emacs -Q --batch -L editors/emacs -l ert \
;;         -l editors/emacs/test/tallow-mode-test.el \
;;         -f ert-run-tests-batch-and-exit
;;
;; or "make test-emacs".  The indentation tests re-indent every Tallow
;; file of the tree that `tallow fmt' keeps formatted (and the inputs of
;; tests/corpus/fmt/) and compare with the formatter's layout.  The
;; tests that run the compiler use build/release/tallow (TALLOW_PROGRAM
;; overrides it).

;;; Code:

(require 'ert)
(require 'tallow-mode)
(require 'bytecomp)
(require 'checkdoc)
(require 'imenu)

(defconst tallow-mode-test-emacs-directory
  (file-name-directory
   (directory-file-name
    (file-name-directory (or load-file-name buffer-file-name))))
  "The editors/emacs directory.")

(defconst tallow-mode-test-top-directory
  (file-name-directory
   (directory-file-name
    (file-name-directory (directory-file-name tallow-mode-test-emacs-directory))))
  "The repository's top directory.")

(defconst tallow-mode-test-program
  (or (getenv "TALLOW_PROGRAM")
      (expand-file-name "build/release/tallow" tallow-mode-test-top-directory))
  "The tallow program the tests run.")

(defmacro tallow-mode-test-with-buffer (text &rest body)
  "Run BODY in a `tallow-mode' buffer holding TEXT, fontified, at its start."
  (declare (indent 1) (debug t))
  `(with-temp-buffer
     (insert ,text)
     (tallow-mode)
     (font-lock-ensure)
     (goto-char (point-min))
     ,@body))

(defun tallow-mode-test-face-at (needle &optional nth)
  "Return the face at the NTH (default first) occurrence of NEEDLE."
  (save-excursion
    (goto-char (point-min))
    (search-forward needle nil nil (or nth 1))
    (let ((face (get-text-property (match-beginning 0) 'face)))
      (if (listp face) (car face) face))))

(defun tallow-mode-test-in-string-p (needle &optional nth)
  "Return non-nil when the NTH occurrence of NEEDLE is inside a string."
  (save-excursion
    (goto-char (point-min))
    (search-forward needle nil nil (or nth 1))
    (nth 3 (syntax-ppss (match-beginning 0)))))

(defun tallow-mode-test-reindent (text)
  "Return TEXT re-indented by `tallow-mode', normalised as `tallow fmt' does.
Trailing whitespace, blank lines at the start and runs of blank
lines go, as the formatter removes them; only the indentation is the
mode's."
  (with-temp-buffer
    (insert text)
    (tallow-mode)
    (let ((inhibit-message t))
      (indent-region (point-min) (point-max)))
    (delete-trailing-whitespace)
    (goto-char (point-min))
    (skip-chars-forward "\n")
    (delete-region (point-min) (point))
    (while (re-search-forward "\n\n\n+" nil t)
      (replace-match "\n\n"))
    (buffer-string)))

(defun tallow-mode-test-file (name)
  "Return the contents of the repository file NAME."
  (with-temp-buffer
    (insert-file-contents (expand-file-name name tallow-mode-test-top-directory))
    (buffer-string)))

;;;; Loading

(ert-deftest tallow-mode-test-auto-mode ()
  "A .tlw file opens in `tallow-mode'."
  (should (eq (cdr (assoc "\\.tlw\\'" auto-mode-alist)) 'tallow-mode))
  (with-temp-buffer
    (setq buffer-file-name "/tmp/example.tlw")
    (set-auto-mode)
    (should (eq major-mode 'tallow-mode))
    (setq buffer-file-name nil)))

(ert-deftest tallow-mode-test-derived ()
  "The mode derives from `prog-mode' and sets the comment and tab variables."
  (with-temp-buffer
    (tallow-mode)
    (should (derived-mode-p 'prog-mode))
    (should (equal comment-start "/* "))
    (should (equal comment-end " */"))
    (should indent-tabs-mode)
    (should (= tab-width 4))
    (should (eq indent-line-function #'tallow-indent-line))))

(ert-deftest tallow-mode-test-comment-region ()
  "`comment-region' writes /* ... */ comments, and uncomments them."
  (with-temp-buffer
    (tallow-mode)
    (insert "let x = 1;")
    (comment-region (point-min) (point-max))
    (should (equal (buffer-string) "/* let x = 1; */"))
    (uncomment-region (point-min) (point-max))
    (should (equal (buffer-string) "let x = 1;"))))

(ert-deftest tallow-mode-test-defcustoms ()
  "The options carry the tallow- prefix and have their defaults."
  (should (equal (default-value 'tallow-program) "tallow"))
  (should (= (default-value 'tallow-indent-offset) 4))
  (should (eq (default-value 'tallow-register-with-eglot) t))
  (dolist (sym '(tallow-program tallow-indent-offset tallow-register-with-eglot
                 tallow-check-arguments tallow-repl-arguments))
    (should (custom-variable-p sym))))

;;;; Syntax

(ert-deftest tallow-mode-test-nested-interpolation ()
  "A string inside an interpolation does not end the string around it."
  (tallow-mode-test-with-buffer
      "let s = \"${xs.join(\"\\n\")} tail ${m[\"k\"]:>5} end\";\nlet y = 1;\n"
    (should (tallow-mode-test-in-string-p "tail"))
    (should (tallow-mode-test-in-string-p "end"))
    (should-not (tallow-mode-test-in-string-p "let y"))
    (should (= 0 (car (syntax-ppss (point-max)))))))

(ert-deftest tallow-mode-test-heredoc ()
  "A heredoc's inner quotes do not end it."
  (tallow-mode-test-with-buffer
      "let h = \"\"\"\nsay \"hi\" and \"${n}\"\n\"\"\";\nlet after = 2;\n"
    (should (tallow-mode-test-in-string-p "say"))
    (should (tallow-mode-test-in-string-p "and"))
    (should-not (tallow-mode-test-in-string-p "after"))))

(ert-deftest tallow-mode-test-characters-and-lambdas ()
  "Character literals hold quotes and braces; a backslash starts a lambda."
  (tallow-mode-test-with-buffer
      "fn f() {\n\tif c == '\"' || c == '{' || c == '\\'' {\n\t\tg(\\(x) { return x; });\n\t}\n}\nlet z = 3;\n"
    (should-not (tallow-mode-test-in-string-p "let z"))
    (should (= 0 (car (syntax-ppss (point-max)))))
    (goto-char (point-min))
    (search-forward "return x")
    (should (= 4 (car (syntax-ppss))))))

(ert-deftest tallow-mode-test-comments ()
  "/* ... */ is a comment; // is not one in Tallow."
  (tallow-mode-test-with-buffer "/* note */ let a = 1; // b\n"
    (should (nth 4 (syntax-ppss 5)))
    (should-not (nth 4 (syntax-ppss (1- (point-max)))))
    (should (eq (tallow-mode-test-face-at "note") 'font-lock-comment-face))))

;;;; Font-lock

;; uuid (0.39) is a primitive type, in an annotation and before its literal
(ert-deftest tallow-mode-test-uuid ()
  "The uuid type has the face of the other primitive types."
  (should (member "uuid" tallow-primitive-types))
  (tallow-mode-test-with-buffer "struct Row {\n\tid: uuid,\n}\n"
    (should (eq (tallow-mode-test-face-at "uuid") 'font-lock-type-face))))

(ert-deftest tallow-mode-test-font-lock ()
  "Keywords, ownership, pure, signatures, variants, numbers and types."
  (tallow-mode-test-with-buffer
      (concat "@gtype\nstruct Counter {\n\tn: i64,\n}\n\n"
              "type Shape =\n\t| Circle { r: f64 }\n\t| Square { side: f64 }\n\t| Empty;\n\n"
              "pure area :: borrow Shape -> f64\n"
              "area(s) = match s {\n\tCircle { r } => 3.14 * r * r,\n\t_ => 0.0,\n}\n\n"
              "pure fn take_it(s: own str) -> own str {\n\tlet t = move s;\n\treturn t;\n}\n\n"
              "let LIMIT = 1_000;\nlet h = 0xff;\n")
    (should (eq (tallow-mode-test-face-at "@gtype") 'font-lock-preprocessor-face))
    (should (eq (tallow-mode-test-face-at "struct") 'font-lock-keyword-face))
    (should (eq (tallow-mode-test-face-at "Counter") 'font-lock-type-face))
    (should (eq (tallow-mode-test-face-at "i64") 'font-lock-type-face))
    (should (eq (tallow-mode-test-face-at "Circle") 'tallow-variant-face))
    (should (eq (tallow-mode-test-face-at "Square") 'tallow-variant-face))
    (should (eq (tallow-mode-test-face-at "Empty") 'tallow-variant-face))
    (should (eq (tallow-mode-test-face-at "Circle" 2) 'tallow-variant-face))
    (should (eq (tallow-mode-test-face-at "pure") 'tallow-pure-face))
    (should (eq (tallow-mode-test-face-at "area ::") 'font-lock-function-name-face))
    (should (eq (tallow-mode-test-face-at "borrow") 'tallow-ownership-face))
    (should (eq (tallow-mode-test-face-at "own str") 'tallow-ownership-face))
    (should (eq (tallow-mode-test-face-at "move") 'tallow-ownership-face))
    (should (eq (tallow-mode-test-face-at "take_it") 'font-lock-function-name-face))
    (should (eq (tallow-mode-test-face-at "match") 'font-lock-keyword-face))
    (should (eq (tallow-mode-test-face-at "3.14") 'font-lock-number-face))
    (should (eq (tallow-mode-test-face-at "1_000") 'font-lock-number-face))
    (should (eq (tallow-mode-test-face-at "0xff") 'font-lock-number-face))
    (should (eq (tallow-mode-test-face-at "LIMIT") 'font-lock-constant-face))))

(ert-deftest tallow-mode-test-font-lock-interpolation ()
  "\"${expr:spec}\": delimiters, expression and spec get their faces."
  (tallow-mode-test-with-buffer "print(\"n = ${count + 1:>5} done\");\n"
    (should (eq (tallow-mode-test-face-at "print") 'font-lock-builtin-face))
    (should (eq (tallow-mode-test-face-at "n =") 'font-lock-string-face))
    (should (eq (tallow-mode-test-face-at "${") 'tallow-interpolation-delimiter-face))
    (should (eq (tallow-mode-test-face-at "count") 'tallow-interpolation-face))
    (should (eq (tallow-mode-test-face-at ":>5") 'tallow-interpolation-delimiter-face))
    (should (eq (tallow-mode-test-face-at "} done") 'tallow-interpolation-delimiter-face))
    (should (eq (tallow-mode-test-face-at "done") 'font-lock-string-face))))

;;;; Indentation

(ert-deftest tallow-mode-test-indent-basic ()
  "Blocks, closers, `} else {', lambdas between arguments, variants."
  (should (equal (tallow-mode-test-reindent
                  (concat "fn main() {\nlet x = f(1,\n2);\nif x > 0 {\nprint(\"a\");\n"
                          "} else {\nprint(\"b\");\n}\nlet r = apply(\\(a) {\nreturn a;\n"
                          "}, \\(b) {\nreturn b;\n}, 4);\n}\n"
                          "type Event =\n| Start\n| Reply {\nstatus: i64,\n}\n| Other;\n"))
                 (concat "fn main() {\n\tlet x = f(1,\n\t\t2);\n\tif x > 0 {\n\t\tprint(\"a\");\n"
                         "\t} else {\n\t\tprint(\"b\");\n\t}\n\tlet r = apply(\\(a) {\n\t\treturn a;\n"
                         "\t}, \\(b) {\n\t\treturn b;\n\t}, 4);\n}\n"
                         "type Event =\n\t| Start\n\t| Reply {\n\t\tstatus: i64,\n\t}\n\t| Other;\n"))))

(ert-deftest tallow-mode-test-indent-continuations ()
  "A continuation keeps its alignment; a fresh one is one level deeper."
  (should (equal (tallow-mode-test-reindent
                  (concat "fn f(n: i64) -> i64\nrequires n > 0\n{\nlet total = n +\nn;\n"
                          "let ok = n > 0 &&\n            n < 9;\nreturn total;\n}\n"))
                 (concat "fn f(n: i64) -> i64\n\trequires n > 0\n{\n\tlet total = n +\n\t\tn;\n"
                         "\tlet ok = n > 0 &&\n\t        n < 9;\n\treturn total;\n}\n"))))

(ert-deftest tallow-mode-test-indent-inline-block ()
  "The body of an inline block is left as written; its closing brace is code."
  (should (equal (tallow-mode-test-reindent
                  "fn now() -> i64 = inline c () -> i64 {\n  return 1;\n      }\n")
                 "fn now() -> i64 = inline c () -> i64 {\n  return 1;\n}\n")))

(ert-deftest tallow-mode-test-indent-fmt-corpus ()
  "Re-indenting the formatter's inputs gives the formatter's output."
  (dolist (input (directory-files
                  (expand-file-name "tests/corpus/fmt" tallow-mode-test-top-directory)
                  t "\\.tlw\\'"))
    (let ((want (tallow-mode-test-file (concat (file-name-sans-extension input) ".out"))))
      (should (equal (cons input (tallow-mode-test-reindent (tallow-mode-test-file input)))
                     (cons input want))))))

(ert-deftest tallow-mode-test-indent-formatted-tree ()
  "Every formatted Tallow file of the tree keeps its indentation."
  (let ((files (append
                (directory-files-recursively
                 (expand-file-name "src" tallow-mode-test-top-directory) "\\.tlw\\'")
                (directory-files-recursively
                 (expand-file-name "std" tallow-mode-test-top-directory) "\\.tlw\\'")
                (directory-files-recursively
                 (expand-file-name "examples" tallow-mode-test-top-directory) "\\.tlw\\'")
                (directory-files
                 (expand-file-name "tests/corpus/fmt" tallow-mode-test-top-directory)
                 t "\\.out\\'"))))
    (should (> (length files) 50))
    (dolist (file files)
      (let ((text (with-temp-buffer
                    (insert-file-contents file)
                    (buffer-string))))
        (with-temp-buffer
          (insert text)
          (tallow-mode)
          (let ((inhibit-message t))
            (indent-region (point-min) (point-max)))
          (should (equal (cons file (buffer-string)) (cons file text))))))))

(ert-deftest tallow-mode-test-indent-line-keeps-point ()
  "`tallow-indent-line' moves point to the text when it was in the indentation."
  (with-temp-buffer
    (tallow-mode)
    (insert "fn f() {\nreturn 1;\n}\n")
    (goto-char (point-min))
    (forward-line 1)
    (tallow-indent-line)
    (should (equal (buffer-substring (line-beginning-position) (line-end-position))
                   "\treturn 1;"))
    (should (looking-at "return"))))

;;;; Imenu

(ert-deftest tallow-mode-test-imenu ()
  "Functions, signatures, types, tests and constants are in the index."
  (tallow-mode-test-with-buffer
      (concat "let VERSION = \"1\";\n\nstruct Pair {\n\ta: i64,\n}\n\ntype Op = Add | Sub;\n\n"
              "apply :: Op -> borrow Pair -> i64\napply(op, p) = 0;\n\n"
              "pure fn helper(x: i64) -> i64 = x;\n\nfn main() {\n}\n\n"
              "test \"adds two\" {\n\tassert(true);\n}\n")
    (let* ((index (funcall imenu-create-index-function))
           (names (lambda (group) (mapcar #'car (cdr (assoc group index))))))
      (should (assoc "helper" index))
      (should (assoc "main" index))
      (should (equal (funcall names "Types") '("Pair" "Op")))
      (should (equal (funcall names "Signatures") '("apply")))
      (should (equal (funcall names "Tests") '("adds two")))
      (should (equal (funcall names "Constants") '("VERSION"))))))

;;;; Compilation

(defun tallow-mode-test-parse-errors (text)
  "Return (FILE LINE COLUMN TYPE) for each message compile finds in TEXT."
  (with-temp-buffer
    (insert text)
    (compilation-mode)
    (let ((inhibit-message t)
          (found nil))
      (compilation--ensure-parse (point-max))
      (goto-char (point-min))
      (while (not (eobp))
        (let ((msg (get-text-property (point) 'compilation-message)))
          (when msg
            (let ((loc (compilation--message->loc msg)))
              (push (list (caar (compilation--loc->file-struct loc))
                          (compilation--loc->line loc)
                          (compilation--loc->col loc)
                          (compilation--message->type msg))
                    found))))
        (goto-char (or (next-single-property-change (point) 'compilation-message)
                       (point-max))))
      (nreverse found))))

(ert-deftest tallow-mode-test-compilation ()
  "The diagnostics of tallow check and tallow test are found, typed."
  (should (assq 'tallow compilation-error-regexp-alist-alist))
  (should (memq 'tallow compilation-error-regexp-alist))
  (let ((found (tallow-mode-test-parse-errors
                (concat "b.tlw:2:15: error[E0401]: the initializer: expected `i64`, found `str`\n"
                        "     2 | \tlet x: i64 = \"s\";\n"
                        "       | \t             ^\n"
                        "src/m.tlw:9:1: note: declared here\n"
                        "tallow: 2 errors\n"
                        "# assertion failed at tests/a.tlw:4\n"
                        "not ok 1 /a/adds\n"
                        "tallow: contract violated: ensures result > n (script.tlw:2)\n"))))
    (should (equal found
                   '(("b.tlw" 2 15 2)
                     ("src/m.tlw" 9 1 0)
                     ("tests/a.tlw" 4 nil 2)
                     ("script.tlw" 2 nil 2))))))

(ert-deftest tallow-mode-test-compilation-real ()
  "The rules match what tallow check really prints."
  (skip-unless (file-executable-p tallow-mode-test-program))
  (let ((dir (make-temp-file "tallow-mode-test-" t)))
    (unwind-protect
        (let ((file (expand-file-name "bad.tlw" dir)))
          (with-temp-file file
            (insert "fn main() {\n\tlet x: i64 = \"s\";\n}\n"))
          (let ((out (with-temp-buffer
                       (let ((default-directory (file-name-as-directory dir)))
                         (call-process tallow-mode-test-program nil t nil "check" "bad.tlw"))
                       (buffer-string))))
            (should (equal (car (tallow-mode-test-parse-errors out))
                           '("bad.tlw" 2 15 2)))))
      (delete-directory dir t))))

;;;; Commands

(ert-deftest tallow-mode-test-format-buffer ()
  "`tallow-format-buffer' lays the buffer out as tallow fmt does."
  (skip-unless (file-executable-p tallow-mode-test-program))
  (let ((tallow-program tallow-mode-test-program))
    (with-temp-buffer
      (insert (tallow-mode-test-file "tests/corpus/fmt/messy.tlw"))
      (tallow-mode)
      (tallow-format-buffer)
      (should (equal (buffer-string) (tallow-mode-test-file "tests/corpus/fmt/messy.out"))))))

(ert-deftest tallow-mode-test-commands ()
  "The check command line quotes its arguments; the keymap binds the commands."
  (let ((tallow-program "tallow"))
    (should (equal (tallow--command "check" '("-I" "my dir") "a.tlw")
                   "tallow check -I my\\ dir a.tlw")))
  (should (eq (lookup-key tallow-mode-map (kbd "C-c C-c")) #'tallow-check))
  (should (eq (lookup-key tallow-mode-map (kbd "C-c C-f")) #'tallow-format-buffer)))

;;;; eglot

(defvar eglot-server-programs)

(ert-deftest tallow-mode-test-eglot ()
  "Registration adds (tallow-mode . (\"tallow\" \"lsp\")) once, and can be off."
  (let ((eglot-server-programs nil)
        (tallow-program "tallow")
        (tallow-register-with-eglot t))
    (tallow--register-with-eglot)
    (tallow--register-with-eglot)
    (should (equal eglot-server-programs '((tallow-mode "tallow" "lsp")))))
  (let ((eglot-server-programs nil)
        (tallow-program "/opt/tallow/bin/tallow")
        (tallow-register-with-eglot t))
    (tallow--register-with-eglot)
    (should (equal (cdr (assq 'tallow-mode eglot-server-programs))
                   '("/opt/tallow/bin/tallow" "lsp"))))
  (let ((eglot-server-programs '((tallow-mode "mine")))
        (tallow-register-with-eglot t))
    (tallow--register-with-eglot)
    (should (equal eglot-server-programs '((tallow-mode "mine")))))
  (let ((eglot-server-programs nil)
        (tallow-register-with-eglot nil))
    (tallow--register-with-eglot)
    (should (null eglot-server-programs))))

;;;; Lint: byte-compile and checkdoc

(ert-deftest tallow-mode-test-byte-compile ()
  "Both files byte-compile with every warning an error."
  (dolist (file '("tallow-mode.el" "ob-tallow.el"))
    (let ((out (make-temp-file "tallow-mode-test-bc-" t)))
      (unwind-protect
          (let ((byte-compile-error-on-warn t)
                (byte-compile-warnings t)
                (byte-compile-dest-file-function
                 (lambda (source)
                   (expand-file-name (concat (file-name-base source) ".elc") out))))
            (should (byte-compile-file
                     (expand-file-name file tallow-mode-test-emacs-directory))))
        (delete-directory out t)))))

(ert-deftest tallow-mode-test-checkdoc ()
  "Both files are checkdoc clean."
  (dolist (file '("tallow-mode.el" "ob-tallow.el"))
    (let ((problems nil))
      (with-temp-buffer
        (insert-file-contents (expand-file-name file tallow-mode-test-emacs-directory))
        (setq buffer-file-name (expand-file-name file tallow-mode-test-emacs-directory))
        (emacs-lisp-mode)
        (let ((checkdoc-create-error-function
               (lambda (text start _end &optional _unfixable)
                 (push (format "%s:%d: %s" file (line-number-at-pos start) text)
                       problems)
                 nil))
              (checkdoc-autofix-flag 'never)
              (checkdoc-spellcheck-documentation-flag nil))
          (checkdoc-current-buffer t))
        (set-buffer-modified-p nil)
        (setq buffer-file-name nil))
      (should (equal problems nil)))))

(provide 'tallow-mode-test)

;;; tallow-mode-test.el ends here
