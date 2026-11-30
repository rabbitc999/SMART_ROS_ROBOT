# -*- coding: utf-8 -*-
"""Regression tests for the embedded sh engine (doc/06 section 10).

Runs felis_sim.exe in three modes (exec / input / ticks) and asserts the exact
stdout/stderr split. All fixture output is ASCII so decoding is unambiguous.
"""
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.join(HERE, "felis_sim.exe")

cases = []


def add(name, mode, args, want_out, want_err, want_rc=0):
    cases.append((name, mode, args, want_out, want_err, want_rc))


# ---- assignment / typing / expression ----
add("assign-and-types", "exec",
    ['$x:=200; $v:=3.14; $s:="arm"; echo {$x} {$v} {$s}'],
    "200 3.14 arm\r\n", "")
add("expression-precedence", "exec",
    ['$z:=200+50*2; $m:=200&0xFF; echo {$z} {$m}'],
    "300 200\r\n", "")
add("compound-assign", "exec",
    ['$i:=1; $i+=4; $i*=2; echo {$i}'],
    "10\r\n", "")
add("interp-format", "exec",
    ['$x:=200; $v:=3.14159; echo "{$x:03d}" "{$v:.2f}"'],
    "200 3.14\r\n", "")

# ---- command substitution ----
add("cmdsubst-int", "exec",
    ['$r:={echo -n 5}+1; echo {$r}'],
    "6\r\n", "")
add("cmdsubst-str", "exec",
    ['$t:={echo -n ok}; echo {$t}'],
    "ok\r\n", "")

# ---- write-only stream variables ----
add("stream-vars", "exec",
    ['$stdio:="hello\\r\\n"; $stderr:="oops\\r\\n"'],
    "hello\r\n", "oops\r\n")

# ---- control flow ----
add("if-else", "exec",
    ['$x:=5; if ($x>3) { echo big } else { echo small }'],
    "big\r\n", "")
add("while-loop", "exec",
    ['$i:=0; while ($i<3) { echo {$i}; $i+=1 }'],
    "0\r\n1\r\n2\r\n", "")
add("for-break", "exec",
    ['for ($j:=0; $j<10; $j+=1) { if ($j==3) { break }; echo {$j} }'],
    "0\r\n1\r\n2\r\n", "")
add("for-continue", "exec",
    ['for ($j:=0; $j<5; $j+=1) { if ($j==2) { continue }; echo {$j} }'],
    "0\r\n1\r\n3\r\n4\r\n", "")

# ---- redirection and pipe ----
add("redirect-var", "exec",
    ['echo -n cap > $c; echo {$c}'],
    "cap\r\n", "")
add("pipe", "exec",
    ['bat | echo'],
    "12345\r\n", "")
add("cmd-subst-bat", "exec",
    ['$b:={bat:i}; echo {$b}'],
    "12345\r\n", "")
add("redirect-stdio", "exec",
    ['echo -n via-stream > $stdio'],
    "via-stream", "")

# ---- lazy block collection (FL_Input) ----
add("lazy-block", "input",
    ['$x:=5|if ($x>3) {|echo lazy-ok|}'],
    "...> lazy-ok\r\n", "")
add("lazy-abort", "input",
    ['while (1) {|echo nope|abort'],
    "...> ", "")

# ---- timers ----
add("timer-after", "ticks",
    ['2', 'after 20 { echo fired }'],
    "fired\r\n", "")
add("timer-every-list", "exec",
    ['every 100 { echo tick }; timer list'],
    "0 every 10 10 com0\r\n", "")
add("timer-clear", "ticks",
    ['1', 'every 10 { echo tick }; timer clear'],
    "", "")

# ---- variable-length strings and string methods ----
add("str-len-upper-substr", "exec",
    ['$s:="Hello World"; echo {$s.len()} {$s.upper()} {$s.substr(0,5)}'],
    "11 HELLO WORLD Hello\r\n", "")
add("str-find-contains-trim", "exec",
    ['$s:="  abc  "; echo {$s.find("b")} {$s.contains("z")} {$s.trim()}'],
    "3 0 abc\r\n", "")

# ---- array / dict / set / tuple ----
add("array-literal-index-methods", "exec",
    ['$a:=[1,2,3]; $a.push(4); echo {$a.len()} {$a[0]} {$a[3]}; echo {$a.pop()}'],
    "4 1 4\r\n4\r\n", "")
add("dict-literal", "exec",
    ['$d:={"k":1,"k2":2}; echo {$d.len()} {$d.get("k")} {$d.get("k2")}'],
    "2 1 2\r\n", "")
add("dict-literal-values", "exec",
    ['$d:={"a":1+2,"b":"x"}; echo {$d.get("a")} {$d.get("b")}'],
    "3 x\r\n", "")
add("dict-literal-nested", "exec",
    ['$d:={"a":{"b":7}}; echo {$d.get("a").get("b")}'],
    "7\r\n", "")
add("dict-methods", "exec",
    ['$d:=dict("x",1,"y",2); $d.set("z",9); echo {$d.get("x")} {$d.get("z")} {$d.len()} {$d.has("y")}'],
    "1 9 3 1\r\n", "")
add("set-methods", "exec",
    ['$st:=set("a","b"); $st.add("c"); echo {$st.has("a")} {$st.has("z")} {$st.len()}'],
    "1 0 3\r\n", "")
add("tuple-index", "exec",
    ['$t:=tuple(10,"ok"); echo {$t[0]} {$t[1]} {$t.len()}'],
    "10 ok 2\r\n", "")
add("array-join", "exec",
    ['$s:="a,b,c"; $sep:=","; echo {$s.split($sep).len()}'],
    "3\r\n", "")

# ---- index assignment (read/write) ----
add("index-assign-array", "exec",
    ['$a:=[1,2,3]; $a[0]:=9; echo {$a[0]} {$a[1]}'],
    "9 2\r\n", "")
add("index-assign-dict", "exec",
    ['$m:={"aaa":1}; $m["aaa"]:=7; $m["bbb"]:=8; echo {$m["aaa"]} {$m["bbb"]} {$m.len()}'],
    "7 8 2\r\n", "")
add("index-assign-compound", "exec",
    ['$a:=[1,2]; $a[1]+=5; echo {$a[1]}'],
    "7\r\n", "")

# ---- hash table: growth + tombstone deletion ----
add("dict-hash-growth", "exec",
    ['$d:={"k0":0,"k1":1,"k2":2,"k3":3,"k4":4,"k5":5,"k6":6,"k7":7}; '
     '$d.set("k8",8); $d.set("k9",9); $d.set("k10",10); $d.set("k11",11); '
     '$d.set("k12",12); echo {$d.get("k0")} {$d.get("k7")} {$d.get("k12")} {$d.len()}'],
    "0 7 12 13\r\n", "")
add("dict-hash-del", "exec",
    ['$d:={"a":1,"b":2,"c":3}; $d.del("b"); echo {$d.has("a")} {$d.has("b")} {$d.has("c")} {$d.get("c")}'],
    "1 0 1 3\r\n", "")
add("set-hash-ops", "exec",
    ['$s:=set("a","b","c"); $s.add("d"); $s.remove("b"); echo {$s.len()} {$s.has("a")} {$s.has("b")} {$s.has("d")}'],
    "3 1 0 1\r\n", "")

# ---- C function table (hash dispatch) ----
add("c-func-dotted", "exec",
    ['echo {car.forward(2,3)}'],
    "32\r\n", "")

# ---- complex-typed system variable seeded from C ----
add("sysvar-complex", "exec",
    ['echo {$CONFIG[0]} {$CONFIG.len()}'],
    "42 1\r\n", "")
add("nested-containers", "exec",
    ['$t:=tuple([1,2],set(3)); echo {$t[0][1]} {$t[1].len()}'],
    "2 1\r\n", "")

# ---- capability guard: prime sieve via func / loop / modulo / array ----
add("primes-2-100", "exec",
    ['func is_prime($n) { if ($n < 2) { return 0 }; if ($n == 2) { return 1 }; '
     'if ($n % 2 == 0) { return 0 }; $i := 3; '
     'while ($i * $i <= $n) { if ($n % $i == 0) { return 0 }; $i += 2 }; return 1 }; '
     '$primes := []; $cnt := 0; '
     'for ($k := 2; $k <= 100; $k += 1) { if (is_prime($k)) { $primes.push($k); $cnt += 1 } }; '
     'echo "count={$cnt} first={$primes[0]} last={$primes[$cnt-1]}"'],
    "count=25 first=2 last=97\r\n", "")

# ---- user functions ----
add("func-typed-params", "exec",
    ['func ff($x : int, $y : str) { echo {$x}; echo {$y}; return $x+1 }; echo {ff(2,"ok")}'],
    "2\r\nok\r\n3\r\n", "")
add("func-untyped-return", "exec",
    ['func add($a, $b) { return $a+$b }; echo {add(3,4)}'],
    "7\r\n", "")
add("func-nested-call", "exec",
    ['func sq($n) { return $n*$n }; func twice($n) { return sq($n)+sq($n) }; echo {twice(3)}'],
    "18\r\n", "")
add("func-chain-3", "exec",
    ['func inc($n) { return $n+1 }; echo {inc(inc(inc(5)))}'],
    "8\r\n", "")


# ---- loop / break / continue ----
add("loop-break", "exec",
    ['$i:=0; loop { $i+=1; if ($i>=3) { break }; echo {$i} }; echo "done={$i}"'],
    "1\r\n2\r\ndone=3\r\n", "")
add("loop-continue", "exec",
    ['$i:=0; $sum:=0; loop { $i+=1; if ($i>5) { break }; if ($i==2) { continue }; $sum+=$i }; echo "sum={$sum}"'],
    "sum=13\r\n", "")

# ---- nil / multi-value return / error handling ----
add("nil-compare", "exec",
    ['$e:=nil; echo {$e==nil} {$e!=1}'],
    "1 1\r\n", "")
add("multi-return-tuple", "exec",
    ['func ff() { return 10, nil }; $r:=ff(); echo {$r[0]} {$r[1]==nil}'],
    "10 1\r\n", "")
add("multi-return-error", "exec",
    ['func ff() { return nil, "err" }; $r:=ff(); echo {$r[0]==nil} {$r[1]}'],
    "1 err\r\n", "")
add("unpack-ok", "exec",
    ['func ff() { return 7, nil }; $v, $err := ff(); echo {$v} {$err==nil}'],
    "7 1\r\n", "")
add("unpack-error-if", "exec",
    ['func ff() { return nil, "err" }; $v, $err := ff(); if ($err != nil) { echo "failed={$err}" } else { echo "ok={$v}" }'],
    "failed=err\r\n", "")


# ---- int / float conversion rules ----
add("int-from-float", "exec",
    ['echo {int(3.14)} {int(-3.9)}'],
    "3 -3\r\n", "")
add("int-from-int-str", "exec",
    ['echo {int(7)} {int("42")}'],
    "7 42\r\n", "")
add("int-auto-promote-add", "exec",
    ['echo {1+2.5}'],
    "3.5\r\n", "")
add("int-explicit-bitop", "exec",
    ['echo {int(3.5)%2} {int(3.5)&2} {~int(3.5)}'],
    "1 2 -4\r\n", "")
add("float-mod-rejected", "exec",
    ['$x:=3.5%2; echo {$x}'],
    "{}\r\n", "expression error: 3.5%2\r\n")
add("float-and-rejected", "exec",
    ['$x:=3.5&2'],
    "", "expression error: 3.5&2\r\n", 1)
add("float-bnot-rejected", "exec",
    ['$x:=~3.5'],
    "", "expression error: ~3.5\r\n", 1)


# ---- integer division // and modulo % ----
add("idiv-basic", "exec",
    ['echo {7//2} {9//3} {-7//2} {7%2}'],
    "3 3 -3 1\r\n", "")
add("idiv-vs-div", "exec",
    ['echo {7/2} {int(7/2)}'],
    "3.5 3\r\n", "")
add("idiv-precedence-chain", "exec",
    ['echo {20//3//2} {1+7//2}'],
    "3 4\r\n", "")
add("idiv-vars-and-int", "exec",
    ['$a:=17; $b:=5; echo {$a//$b} {$a%$b} {int(7.9)//2}'],
    "3 2 3\r\n", "")
add("idiv-by-zero-rejected", "exec",
    ['$x:=7//0'],
    "", "expression error: 7//0\r\n", 1)
add("idiv-float-rejected", "exec",
    ['$x:=7.0//2'],
    "", "expression error: 7.0//2\r\n", 1)


# ---- static checks ----
add("check-undefined-var", "exec",
    ['echo {$undefined_var}'],
    "", "check: undefined variable $undefined_var\r\n", 1)
add("check-undefined-func", "exec",
    ['echo {nosuchfunc(1)}'],
    "", "check: undefined function nosuchfunc\r\n", 1)
add("check-arity", "exec",
    ['func add($a,$b){return $a+$b}; echo {add(1)}'],
    "", "check: add expects 2 args, got 1\r\n", 1)


# ---- module / namespace ----
add("dotted-user-func", "exec",
    ['func motor.move($a,$b){return $a+$b}; echo {motor.move(4,5)}'],
    "9\r\n", "")
add("dotted-depth3", "exec",
    ['func a.b.c(){return 3}; echo {a.b.c()}'],
    "3\r\n", "")
add("module-single", "exec",
    ['module motor { func move($a,$b){return $a+$b} }; echo {motor.move(4,5)}'],
    "9\r\n", "")
add("module-multi-func", "exec",
    ['module led { func on(){return 1} func off(){return 0} }; echo {led.on()} {led.off()}'],
    "1 0\r\n", "")
add("module-nested", "exec",
    ['module outer { module inner { func val(){return 42} } }; echo {outer.inner.val()}'],
    "42\r\n", "")


# ---- lightweight error propagation ----
add("try-ok", "exec",
    ['func ff(){return 7,nil}; $v:=ff()?; echo {$v}'],
    "7\r\n", "")
add("try-propagate", "exec",
    ['func ff(){return nil,"oops"}; $v:=ff()?; echo after'],
    "", "error: oops\r\n", 0)
add("try-nested-propagate", "exec",
    ['func inner(){return nil,"deep"}; func outer(){ $x:=inner()?; return $x }; $r:=outer()?; echo after'],
    "", "error: deep\r\n", 0)
add("err-nil-initial", "exec",
    ['echo {err()==nil}'],
    "1\r\n", "")
add("guard-pass", "exec",
    ['$x:=5; guard ($x>3); echo passed'],
    "passed\r\n", "")
add("guard-fail", "exec",
    ['guard (0); echo should-not-run'],
    "", "error: guard failed\r\n", 0)


failed = 0
for name, mode, args, want_out, want_err, want_rc in cases:
    p = subprocess.run([SIM, mode] + args, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    out = p.stdout.decode("ascii", "replace")
    err = p.stderr.decode("ascii", "replace")
    ok = True
    if p.returncode != want_rc:
        print("FAIL", name, "rc", p.returncode, want_rc); ok = False
    if out != want_out:
        print("FAIL", name, "stdout", repr(out), "want", repr(want_out)); ok = False
    if err != want_err:
        print("FAIL", name, "stderr", repr(err), "want", repr(want_err)); ok = False
    if ok:
        print("PASS", name)
    else:
        failed += 1

print("failed:", failed)
raise SystemExit(1 if failed else 0)
