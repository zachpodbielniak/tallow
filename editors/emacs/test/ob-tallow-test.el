;;; ob-tallow-test.el --- ERT tests for ob-tallow -*- lexical-binding: t; -*-

;; SPDX-License-Identifier: AGPL-3.0-or-later
;; Copyright (C) 2026 Zach Podbielniak

;;; Commentary:

;; Run from the repository's top directory, after "make":
;;
;;   emacs -Q --batch -L editors/emacs -l ert \
;;         -l editors/emacs/test/ob-tallow-test.el \
;;         -f ert-run-tests-batch-and-exit
;;
;; or "make test-emacs".  The blocks run the freshly built
;; build/release/tallow (TALLOW_PROGRAM overrides it) with the tree's
;; standard library; the tests that run it are skipped when it is not
;; built.  Hermetic: the temporary files a block uses are removed.

;;; Code:

(require 'ert)
(require 'org)
(require 'ob-tallow)

(defconst ob-tallow-test-top-directory
  (file-name-as-directory
   (expand-file-name "../../.." (file-name-directory (or load-file-name buffer-file-name))))
  "The repository's top directory.")

(defconst ob-tallow-test-program
  (or (getenv "TALLOW_PROGRAM")
      (expand-file-name "build/release/tallow" ob-tallow-test-top-directory))
  "The tallow program the tests run.")

(defun ob-tallow-test-have-suet-p ()
  "Return non-nil when tallow and tallow-suet are built."
  (and (file-executable-p ob-tallow-test-program)
       (file-executable-p (expand-file-name "tallow-suet"
                                            (file-name-directory ob-tallow-test-program)))))

(defmacro ob-tallow-test-with-org (text &rest body)
  "Run BODY in an Org buffer holding TEXT, at its first source block.
The tallow under test runs the blocks, with the tree's std/."
  (declare (indent 1) (debug t))
  `(let ((ob-tallow-program ob-tallow-test-program)
         (ob-tallow-default-flags
          (list "--std" (expand-file-name "std" ob-tallow-test-top-directory)))
         (ob-tallow-default-backend "suet")
         (org-confirm-babel-evaluate nil)
         (inhibit-message t))
     (with-temp-buffer
       (org-mode)
       (insert ,text)
       (goto-char (point-min))
       (re-search-forward "^#\\+begin_src")
       (beginning-of-line)
       ,@body)))

(defun ob-tallow-test-run (text)
  "Return the result of the first source block of the Org TEXT."
  (ob-tallow-test-with-org text
    (org-babel-execute-src-block)))

;;;; The program a block becomes (no tallow needed)

(ert-deftest ob-tallow-test-split ()
  "Items stay at the top level, everything else goes into main."
  (let ((parts (ob-tallow--split
                (concat "import tallow.math;\n"
                        "fn square(x: i64) -> i64 {\n\treturn x * x;\n}\n"
                        "let n = 3;\n"
                        "if n > 2 {\n\tprint(\"big\");\n}\n"
                        "type Op = Add | Sub;\n"
                        "twice :: i64 -> i64\ntwice(x) = x * 2;\n\n"
                        "square(n)\n"))))
    (should (equal (car parts)
                   '("import tallow.math;\n"
                     "fn square(x: i64) -> i64 {\n\treturn x * x;\n}\n"
                     "type Op = Add | Sub;\n"
                     "twice :: i64 -> i64\ntwice(x) = x * 2;\n")))
    (should (equal (cdr parts)
                   '("let n = 3;\n"
                     "if n > 2 {\n\tprint(\"big\");\n}\n"
                     "\n"
                     "square(n)\n")))))

(ert-deftest ob-tallow-test-expand ()
  "Variables become lets at main's start; the last expression is printed."
  (should (equal (org-babel-expand-body:tallow
                  "fn sq(x: i64) -> i64 = x * x;\nsq(n) + 1"
                  '((:var . ("n" . 5)) (:result-params "value")))
                 (concat "fn sq(x: i64) -> i64 = x * x;\n\n"
                         "fn main() {\n\tlet n = 5;\n"
                         "\tprint(\"@@ob-tallow-value@@${sq(n) + 1}\");\n}\n")))
  ;; output: nothing is printed for the block
  (should (equal (org-babel-expand-body:tallow
                  "print(\"hi\");"
                  '((:result-params "output")))
                 "fn main() {\n\tprint(\"hi\");\n}\n"))
  ;; a block with its own main gets the variables at the start of it
  (should (equal (org-babel-expand-body:tallow
                  "fn main() {\n\tprint(\"${n}\");\n}\n"
                  '((:var . ("n" . 2)) (:result-params "value")))
                 "fn main() {\n\tlet n = 2;\n\tprint(\"${n}\");\n}\n")))

(ert-deftest ob-tallow-test-literals ()
  "Org values become Tallow literals."
  (should (equal (ob-tallow--literal 42) "42"))
  (should (equal (ob-tallow--literal 2.5) "2.5"))
  (should (equal (ob-tallow--literal 3.0) "3.0"))
  (should (equal (ob-tallow--literal "a \"q\" ${x}\n") "\"a \\\"q\\\" \\${x}\\n\""))
  (should (equal (ob-tallow--literal '(1 2 3)) "[1, 2, 3]"))
  (should (equal (ob-tallow--literal '(("a" 1) hline ("b" 2))) "[[\"a\", 1], [\"b\", 2]]")))

(ert-deftest ob-tallow-test-value-line ()
  "A last line is printed only when it is an expression."
  (should (ob-tallow--value-line-p "x + 1"))
  (should (ob-tallow--value-line-p "\"hi\".upper()"))
  (should-not (ob-tallow--value-line-p "x + 1;"))
  (should-not (ob-tallow--value-line-p "print(\"hi\")"))
  (should-not (ob-tallow--value-line-p "for i in 0..3 {\n}"))
  (should-not (ob-tallow--value-line-p "let x = 1")))

(ert-deftest ob-tallow-test-registration ()
  "Blocks tangle to .tlw and edit in `tallow-mode'."
  (should (equal (cdr (assoc "tallow" org-babel-tangle-lang-exts)) "tlw"))
  (should (fboundp 'org-babel-execute:tallow))
  (with-temp-buffer
    (org-mode)
    (insert "#+begin_src tallow\nlet x = 1;\n#+end_src\n")
    (should (eq (org-src-get-lang-mode "tallow") 'tallow-mode))))

;;;; Running blocks

(ert-deftest ob-tallow-test-value ()
  "The value of the last expression is the result."
  (skip-unless (ob-tallow-test-have-suet-p))
  (should (equal (ob-tallow-test-run
                  (concat "#+begin_src tallow :var n=5\n"
                          "fn square(x: i64) -> i64 = x * x;\n\n"
                          "print(\"not the result\");\n"
                          "let total = square(n) + 1;\ntotal\n#+end_src\n"))
                 26))
  (should (equal (ob-tallow-test-run
                  "#+begin_src tallow\n\"tallow\".upper()\n#+end_src\n")
                 "TALLOW")))

(ert-deftest ob-tallow-test-output ()
  "With :results output the result is what the program printed."
  (skip-unless (ob-tallow-test-have-suet-p))
  (should (equal (ob-tallow-test-run
                  (concat "#+begin_src tallow :results output\n"
                          "for i in 0..3 {\n\tprint(\"i=${i}\");\n}\n#+end_src\n"))
                 "i=0\ni=1\ni=2\n")))

(ert-deftest ob-tallow-test-vars ()
  "Numbers, texts and lists arrive as lets."
  (skip-unless (ob-tallow-test-have-suet-p))
  (should (equal (ob-tallow-test-run
                  (concat "#+begin_src tallow :var xs='(1 2 3) :var name=\"Bob \\\"B\\\"\"\n"
                          "\"${xs.len()} ${name}\"\n#+end_src\n"))
                 "3 Bob \"B\"")))

(ert-deftest ob-tallow-test-own-main-and-args ()
  "A block with its own main runs as it is, with :args."
  (skip-unless (ob-tallow-test-have-suet-p))
  (should (equal (ob-tallow-test-run
                  (concat "#+begin_src tallow :args \"two words\" x :results output\n"
                          "fn main(args: [str]) {\n\tprint(\"${args.len() - 1} ${args[1]}\");\n}\n"
                          "#+end_src\n"))
                 "2 two words\n")))

(ert-deftest ob-tallow-test-flags ()
  "The block's :flags reach tallow: a step limit stops a loop."
  (skip-unless (ob-tallow-test-have-suet-p))
  (let ((result (ob-tallow-test-run
                 (concat "#+begin_src tallow :flags \"--max-steps 10000\" :error yes\n"
                         "var i = 0;\nwhile true {\n\ti += 1;\n}\n#+end_src\n"))))
    (should (string-match-p "limit reached" result))))

(ert-deftest ob-tallow-test-error ()
  "A failing block signals, or with :error gives tallow's message."
  (skip-unless (ob-tallow-test-have-suet-p))
  (let ((result (ob-tallow-test-run
                 "#+begin_src tallow :error yes\nlet x: i64 = \"s\";\n#+end_src\n")))
    (should (string-match-p (regexp-quote "error[E0401]") result)))
  (should-error (ob-tallow-test-run "#+begin_src tallow\nlet x: i64 = \"s\";\n#+end_src\n")
                :type 'user-error))

(ert-deftest ob-tallow-test-no-sessions ()
  "Sessions are refused."
  (should-error (ob-tallow-test-run
                 "#+begin_src tallow :session s\n1\n#+end_src\n")
                :type 'user-error))

(provide 'ob-tallow-test)

;;; ob-tallow-test.el ends here
