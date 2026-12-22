/- The Lean kernel's own answer to each `eth` call, for the Ethernet simulator
(test/genet-sim/sim.c), as test/xhci-sim/Oracle.lean gives them for `xhci`: a line
`e CAP OP X Y` gets `STATUS DEVOP USBA USBB` from `sysEth` in LeanOS/Kernel.lean, with the USB
driver's capabilities as the manifest gives them; `bufs` lists `ethBuf 0` to `ethBuf 23`. -/
import LeanOS.Kernel
open LeanOS

def words (line : String) : List Nat :=
  ((line.splitOn " ").filter (fun w => !w.isEmpty)).map (fun w => (String.ofList (w.toList.filter Char.isDigit)).toNat!)

def main : IO Unit := do
  let s := { init 0x3c100000 with cur := usbTask }
  let some t := nth? s.tasks usbTask | IO.println "no USB task"
  let stdin ← IO.getStdin
  let stdout ← IO.getStdout
  repeat
    let line ← stdin.getLine
    if line.isEmpty then break
    if line.startsWith "bufs" then
      for k in [0:ethRx + ethTx] do stdout.putStrLn s!"{ethBuf k}"
    else if line.startsWith "e" then
      match words (line.drop 1).toString with
      | [cap, op, x, y] =>
        let r := sysEth s t cap op x y
        let status := match nth? r.state.tasks usbTask with
          | some t' => (match t'.result with | v :: _ => v | [] => 99)
          | none => 98
        stdout.putStrLn s!"{status} {r.devOp} {r.usbA} {r.usbB}"
      | _ => stdout.putStrLn "?"
    else stdout.putStrLn "?"
    stdout.flush
