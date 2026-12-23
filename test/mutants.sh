#!/bin/bash
# Breaks the kernel on purpose, one way at a time, and checks the proofs reject each
# break. A mutant that still builds means a guarantee is weaker than it claims.
set -u
cd "$(dirname "$0")/.."
# The mutants: a name, text in LeanOS/Kernel.lean, and what it becomes. test/mutants.py
# runs them, several at once (JOBS, default half the cores), each in its own copy of the
# project, so the working tree is never touched.
mutant() { printf '%s\0%s\0%s\0%s\0' LeanOS/Kernel.lean "$1" "$2" "$3"; }
# the journal's model (its proof is LeanOS/Journal.lean)
mutant_journal() { printf '%s\0%s\0%s\0%s\0' LeanOS/JournalModel.lean "$1" "$2" "$3"; }

{
mutant "derive grants whatever is asked" \
  "⟨o, c.rights.meet (Rights.ofBits bits), c.badge⟩" "⟨o, Rights.ofBits bits, c.badge⟩"
mutant "derive lets a task pick its badge" \
  "⟨o, c.rights.meet (Rights.ofBits bits), c.badge⟩" "⟨o, c.rights.meet (Rights.ofBits bits), bits⟩"
mutant "level-2 table points past the 16 level-3 tables" \
  "def l2Word (l3 k : Nat) : Nat := if k < l3Tables then" "def l2Word (l3 k : Nat) : Nat := if k < l3Tables + 1 then"
mutant "level-3 table keeps the last mapping of a page, not the first" \
  "(revOnto (mapsOf s i) .nil)" "(mapsOf s i)"
mutant "level-3 table puts a page's word one entry along" \
  "l3Fill s (a.setIfInBounds m.vpn (pageDesc s m)) ms" "l3Fill s (a.setIfInBounds (m.vpn + 1) (pageDesc s m)) ms"
mutant "level-3 table lets user mode run physical page 0 where nothing is mapped" \
  "  | n + 1, a => zeros n (a.push 0)" "  | n + 1, a => zeros n (a.push 1027)"
mutant "map ignores the capability's frames" \
  "app (runMaps vpn base c.rights count)" "app (runMaps vpn (base + 1) c.rights count)"
mutant "derive cuts a piece past the end of the run" \
  "else if offset + count ≤ n then some (.frames (base + offset) count) else none" "else some (.frames (base + offset) count)"
mutant "map outside the user window" \
  "if vpn + count ≤ userPages && c.rights.r &&" "if c.rights.r &&"
mutant "write skips the page check" \
  "allReadable t.maps ((va - userBase) / pageSize)" "true || allReadable t.maps ((va - userBase) / pageSize)"
mutant "send without the send right" \
  "if c.rights.w then
        match grantOf" "if true then
        match grantOf"
mutant "receive without the receive right" \
  "if c.rights.r then
        match findSender" "if true then
        match findSender"
mutant "grant without the grant right" \
  "else if ep.rights.x then" "else if true then"
mutant "grant an endpoint capability" \
  "      | .frames _ _ => some (some g)
      | _ => none" "      | .frames _ _ => some (some g)
      | .endpoint _ => some (some g)
      | _ => none"
mutant "sender picks its own badge" \
  "let m : Msg := ⟨c.badge, w0, w1, w2, g, call⟩" "let m : Msg := ⟨w0, w0, w1, w2, g, call⟩"
mutant "reply wakes a task that is not waiting for it" \
  "    if awaitsFrom s.tasks j s.cur then" "    if true then"
mutant "reply hands over the replier's capabilities" \
  "ret (wake (setTask s j { u with status := .ready, result := 0 :: w0 :: w1 :: w2 :: .nil }) j) t'" "ret (wake (setTask s j { u with status := .ready, caps := t.caps, result := 0 :: w0 :: w1 :: w2 :: .nil }) j) t'"
mutant "manifest gives mallory the grant right" \
  "epCap 0 false true false 2" "epCap 0 false true true 2"
mutant "manifest gives mallory the receive right" \
  "epCap 0 false true false 2" "epCap 0 true true false 2"
mutant "map framebuffer frames without checking the firmware's address" \
  "(fbSane s.fbBase && base + count ≤ devBase)" "(base + count ≤ devBase)"
mutant "accept a framebuffer that overlaps the frame pool" \
  "b % pageSize == 0 && frameBase + poolFrames * pageSize ≤ b" "b % pageSize == 0 && frameBase ≤ b"
mutant "manifest gives mallory the framebuffer" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (runCap poolFrames fbPages Rights.rw)"
mutant "framebuffer frames count as slot 0's" \
  "if f < poolFrames then f / framesPerTask else if f < devBase then displayTask else inputTask" "if f < poolFrames then f / framesPerTask else if f < devBase then 0 else inputTask"
mutant "an interrupt wakes whoever waits on any line" \
  "    | .waitingIrq k => if k == n then some j else findIrqWaiter n ts (j + 1)" "    | .waitingIrq _ => some j"
mutant "manifest gives mallory the UART" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (runCap devBase devPages Rights.rw)"
mutant "manifest gives mallory the UART's interrupt" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (irqCap uartIrq)"
mutant "grant an interrupt capability" \
  "      | .frames _ _ => some (some g)
      | _ => none" "      | _ => some (some g)"
mutant "accept a framebuffer that overlaps the peripherals" \
  "b + fbPages * pageSize ≤ 0xFE000000" "b + fbPages * pageSize ≤ 2 ^ 36"
mutant "verify ignores the manifest" \
  "if openSlot i || eqList h (expectedHash i) then" "if true then"
mutant "tasks start ready, unchecked" \
  "def mkTask (i : Nat) : Task := ⟨initCaps i, initMaps i, .unverified, .nil, .nil, .nil⟩" "def mkTask (i : Nat) : Task := ⟨initCaps i, initMaps i, .ready, .nil, .nil, .nil⟩"
mutant "a stopped task may make system calls" \
  "    | .ready => runCall s t num a0 a1 a2 a3 a4" "    | .ready => runCall s t num a0 a1 a2 a3 a4
    | .dead => runCall s t num a0 a1 a2 a3 a4"
mutant "user pages always executable" \
  "privNoExec + (if m.rights.x then 0 else userNoExec)" "privNoExec + 0"
mutant "read-only pages writable" \
  "(if m.rights.w then apUserRW else apUserRO)" "apUserRW"
mutant "kernel RAM executable from user mode" \
  "0 + dValid + attrNormal + shInner + accessFlag + userNoExec" "0 + dValid + attrNormal + shInner + accessFlag"
mutant "kernel RAM readable from user mode" \
  "0 + dValid + attrNormal + shInner + accessFlag + userNoExec" "0 + dValid + attrNormal + apUserRO + shInner + accessFlag + userNoExec"
mutant "scheduler may pick a waiting task" \
  "if runnable busy ts j then some j else findReady busy ts (j + 1) fuel" "some j"
mutant "start leaves other tasks' mappings of the slot" \
  "maps := dropMaps k t.maps" "maps := t.maps"
mutant "start leaves other tasks' capabilities to the slot" \
  "caps := dropCaps k t.caps" "caps := t.caps"
mutant "start leaves grants of the slot's frames in waiting messages" \
  "| some c => if capInSlot k c then none else some c" "| some c => some c"
mutant "start leaves reply slots for the old run" \
  "(if x == k then noTask else x) :: forgetCaller k xs" "x :: forgetCaller k xs"
mutant "a task may restart itself" \
  "if startable u.status && !(k == s.cur) && imageOk" "if startable u.status && imageOk"
mutant "manifest lets mallory start programs" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (launchCap 0)"
mutant "manifest lets the display restart the input driver" \
  "Rights.rw)) (launchCap 6)) (launchCap 7)" "Rights.rw)) (launchCap 4)) (launchCap 7)"
mutant "manifest lets Apps receive on the display's endpoint" \
  "(snoc (frameCaps 16) (epCap 0 false true true 16))" "(snoc (frameCaps 16) (epCap 0 true true true 16))"
mutant "drop keeps the pages it can no longer back" \
  "⟨setTask s s.cur { t with caps := cs, maps := keepBacked cs t.maps, result := 0 :: .nil }," "⟨setTask s s.cur { t with caps := cs, maps := t.maps, result := 0 :: .nil },"
mutant "drop lets a task keep the capability and gain another" \
  "    let cs := removeNth t.caps ci" "    let cs := snoc t.caps ⟨.frames 0 1, Rights.rw, 0⟩"
mutant "manifest lets mallory grant to the file server" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (epCap 1 false true true 2)"
mutant "manifest lets the file server grant to the display" \
  "| 8 => snoc (snoc (snoc (frameCaps 8) (epCap 1 true false false 0)) (blocksCap 0 diskBlocks)) (largeRun 8)" "| 8 => snoc (snoc (snoc (frameCaps 8) (epCap 1 true false false 0)) (blocksCap 0 diskBlocks)) (epCap 0 false true true 8)"
mutant "manifest lets Settings receive the file server's mail" \
  "| 6 => snoc (snoc (frameCaps 6) (epCap 0 false true true 6)) boardCap" "| 6 => snoc (snoc (snoc (frameCaps 6) (epCap 0 false true true 6)) boardCap) (epCap 1 true false false 6)"
mutant "block I/O skips the memory check" \
  "if runFits (runLen count) idx n && capRightFor write c.rights && runPageOk t.maps va (runLen count) write then" "if runFits (runLen count) idx n && capRightFor write c.rights then"
mutant "block I/O without the capability's right" \
  "if runFits (runLen count) idx n && capRightFor write c.rights && runPageOk t.maps va (runLen count) write then" "if runFits (runLen count) idx n && runPageOk t.maps va (runLen count) write then"
mutant "block I/O past the end of the capability" \
  "if runFits (runLen count) idx n && capRightFor write c.rights && runPageOk t.maps va (runLen count) write then" "if capRightFor write c.rights && runPageOk t.maps va (runLen count) write then"
mutant "block run checks the read right for a write" \
  "if runFits (runLen count) idx n && capRightFor write c.rights && runPageOk t.maps va (runLen count) write then" "if runFits (runLen count) idx n && capRightFor false c.rights && runPageOk t.maps va (runLen count) write then"
mutant "block run checks the capability for its first block only" \
  "def runFits (k idx n : Nat) : Bool := Nat.ble k maxRun && Nat.ble (idx + k) n" "def runFits (k idx n : Nat) : Bool := Nat.ble k maxRun && Nat.ble (idx + 1) n"
mutant "block run may end one block past the capability" \
  "def runFits (k idx n : Nat) : Bool := Nat.ble k maxRun && Nat.ble (idx + k) n" "def runFits (k idx n : Nat) : Bool := Nat.ble k maxRun && Nat.ble (idx + k) (n + 1)"
mutant "block run longer than 32 blocks" \
  "def runFits (k idx n : Nat) : Bool := Nat.ble k maxRun && Nat.ble (idx + k) n" "def runFits (k idx n : Nat) : Bool := Nat.ble (idx + k) n"
mutant "block run asks the machine layer for one block more than it checked" \
  "ioRun write (runLen count), b + idx" "ioRun write (runLen count + 1), b + idx"
mutant "block run of count 0 moves a block it did not check" \
  "def runLen (count : Nat) : Nat := if count = 0 then 1 else count" "def runLen (count : Nat) : Nat := count"
mutant "block run checks only the first page" \
  "      ((va + 512 * k - 1 - userBase) / pageSize + 1 - (va - userBase) / pageSize)" "      1"
mutant "block run checks one page too few" \
  "      ((va + 512 * k - 1 - userBase) / pageSize + 1 - (va - userBase) / pageSize)" "      ((va + 512 * k - 1 - userBase) / pageSize - (va - userBase) / pageSize)"
mutant "block run checks writable pages for a disk write" \
  "  | k + 1 => pageRightFor write ms first && allRightFor write ms (first + 1) k" "  | k + 1 => pageRightFor false ms first && allRightFor write ms (first + 1) k"
mutant "a disk read may land in a read-only page" \
  "  | false => writableAt" "  | false => readableAt"
mutant "manifest gives mallory the disk" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) (blocksCap 0 diskBlocks)"
mutant "grant a block capability" \
  "      | .frames _ _ => some (some g)
      | _ => none" "      | .frames _ _ => some (some g)
      | .blocks _ _ => some (some g)
      | _ => none"
mutant "exec skips the page check" \
  "    Nat.ble 1 len && Nat.ble len maxImage && Nat.ble userBase src &&
      allReadable ms" "    Nat.ble 1 len && Nat.ble len maxImage && Nat.ble userBase src &&
      true || allReadable ms"
mutant "exec takes images larger than the code run" \
  "Nat.ble 1 len && Nat.ble len maxImage &&" "Nat.ble 1 len &&"
mutant "a program's second code run is writable" \
  "(2048 * i + 256) moreCodePages Rights.rx" "(2048 * i + 256) moreCodePages ⟨true, true, true⟩"
mutant "a slot's large run reaches into the next slot" \
  "runCap (2048 * i + 1024) 1024 Rights.rw" "runCap (2048 * i + 1024) 1025 Rights.rw"
mutant "exec loads a program into a manifest slot" \
  "  else len == 0" "  else true"
mutant "the process server's slot counts as open" \
  "def openSlot (i : Nat) : Bool := Nat.ble 10 i && Nat.ble i 15" "def openSlot (i : Nat) : Bool := (Nat.ble 10 i && Nat.ble i 15) || i == 0"
mutant "manifest lets Files start programs from the SD card" \
  "  | 9 => snoc (snoc (frameCaps 9) (epCap 0 false true true 9)) (epCap 1 false true true 9)" "  | 9 => snoc (snoc (snoc (frameCaps 9) (epCap 0 false true true 9)) (epCap 1 false true true 9)) (launchCap 10)"
mutant "the display may start the process server" \
  "(runCap poolFrames fbPages Rights.rw)) (launchCap 6))" "(runCap poolFrames fbPages Rights.rw)) (launchCap 0))"
mutant "an open slot may receive the file server's mail" \
  "  | 10 => snoc (snoc (snoc (snoc (snoc (snoc (frameCaps 10) (epCap 0 false true true 10)) (epCap 1 false true true 10))" "  | 10 => snoc (snoc (snoc (snoc (snoc (snoc (frameCaps 10) (epCap 0 false true true 10)) (epCap 1 true true true 10))"
mutant "an open slot sends to the file server as Files" \
  "  | 12 => snoc (snoc (snoc (snoc (snoc (snoc (frameCaps 12) (epCap 0 false true true 12)) (epCap 1 false true true 12))" "  | 12 => snoc (snoc (snoc (snoc (snoc (snoc (frameCaps 12) (epCap 0 false true true 12)) (epCap 1 false true true 9))"
mutant "an open slot asks the process server as another" \
  "(largeRun 13)) (epCap 3 false true true 13)" "(largeRun 13)) (epCap 3 false true true 14)"
mutant "an open slot may receive the process server's mail" \
  "(largeRun 11)) (epCap 3 false true true 11)" "(largeRun 11)) (epCap 3 true true true 11)"
mutant "a program from the card may start another itself" \
  "(largeRun 15)) (epCap 3 false true true 15)" "(largeRun 15)) (launchCap 14)"
mutant "the process server may start the file server" \
  "(epCap 1 false true true 0)) (launchCap 10)" "(epCap 1 false true true 0)) (launchCap 8)"
mutant "the process server speaks to the file server as Files" \
  "(epCap 1 false true true 0)) (launchCap 10)" "(epCap 1 false true true 9)) (launchCap 10)"
mutant "an endpoint nobody remembers the last sender of" \
  "def servedInit : List Nat := 0 :: 0 :: 0 :: 0 :: .nil" "def servedInit : List Nat := 0 :: 0 :: 0 :: .nil"
mutant "a tick wakes sleepers early" \
  "  | .sleeping u => if Nat.ble u now then" "  | .sleeping u => if true then"
mutant "manifest gives the process server the power capability" \
  "           (launchCap 14)) (launchCap 15)" "           (launchCap 14)) powerCap"
mutant "grant the power capability" \
  "      | .frames _ _ => some (some g)
      | _ => none" "      | .frames _ _ => some (some g)
      | .power => some (some g)
      | _ => none"

mutant "the CPU may be overclocked" \
  "def cpuSpeeds : List Nat := 600 :: 1000 :: 1500 :: .nil" "def cpuSpeeds : List Nat := 600 :: 1000 :: 1800 :: .nil"
mutant "board takes any CPU clock it is given" \
  "(match nth? cpuSpeeds value with | some mhz => mhz | none => 0)" "value"
mutant "board skips the rights check" \
  "(if boardChanges req then c.rights.w else c.rights.r)" "true"
mutant "Security also holds the board" \
  "| 7 => snoc (frameCaps 7) (epCap 0 false true true 7)" "| 7 => snoc (snoc (frameCaps 7) (epCap 0 false true true 7)) boardCap"
mutant "a tick moves the clock by two" \
  "rotate { s with now := s.now + 1," "rotate { s with now := s.now + 2,"
mutant "time reports a tick ahead" \
  "ret s t (0 :: s.now :: ms ::" "ret s t (0 :: (s.now + 1) :: ms ::"
mutant "the clock's minutes run past 59" \
  "(secs / 3600, secs / 60 % 60, secs % 60)" "(secs / 3600, secs / 60, secs % 60)"
mutant "sleep rounds down" \
  "let ticks := (ms + tickMs - 1) / tickMs" "let ticks := ms / tickMs"

mutant "USB start skips the DMA check" \
  "if dmaOk s.cur t.caps dma (size % 2 ^ 19 + usbSlack) (bit value 15) then" "if true then"
mutant "USB DMA check ignores the transfer's direction" \
  "Nat.ble (a + n) (frameBase + (b + k) * pageSize) && (if w then c.rights.w else c.rights.r)" "Nat.ble (a + n) (frameBase + (b + k) * pageSize) && true"
mutant "USB DMA check ignores the end of the run" \
  "Nat.ble (a + n) (frameBase + (b + k) * pageSize) && (if w" "true && (if w"
mutant "USB DMA into memory the driver was lent" \
  "     | .frames b k => Nat.ble (framesPerTask * j) b && Nat.ble (b + k) (framesPerTask * (j + 1)) &&" "     | .frames b k =>"
mutant "a receiver gives up before its deadline" \
  "    if !(u == 0) && Nat.ble u now then { t with status := .ready, result := eTimeout :: .nil } else t" "    if !(u == 0) then { t with status := .ready, result := eTimeout :: .nil } else t"
mutant "a receiver told to wait forever gives up" \
  "    if !(u == 0) && Nat.ble u now then { t with status := .ready, result := eTimeout :: .nil } else t" "    if Nat.ble u now then { t with status := .ready, result := eTimeout :: .nil } else t"
mutant "the network service may pass a program's memory on" \
  "(frameCaps 17) (epCap 0 false true false 17)" "(frameCaps 17) (epCap 0 false true true 17)"
mutant "USB DMA check forgets the packet of slack" \
  "(size % 2 ^ 19 + usbSlack)" "(size % 2 ^ 19)"
mutant "a channel's DMA address goes straight to the controller" \
  "if inChan reg && chanReg reg == 0x14 then" "if false then"
mutant "descriptor DMA allowed" \
  "(reg == 0x00C && bit value 30) || (reg == 0x400 && bit value 23) ||" "(reg == 0x00C && bit value 30) ||"
mutant "device mode allowed" \
  "(reg == 0x00C && bit value 30) || (reg == 0x400 && bit value 23) ||" "(reg == 0x400 && bit value 23) ||"
mutant "device mode's registers writable" \
  "(Nat.ble 0x800 reg && Nat.ble (reg + 1) 0xC00) ||" ""
mutant "manifest gives mallory the USB controller" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) usbCap"
mutant "grant the USB capability" \
  "      | .frames _ _ => some (some g)
      | _ => none" "      | .frames _ _ => some (some g)
      | .usbHost => some (some g)
      | _ => none"

# the xHCI controller (LeanOS/Xhci.lean): every address in what the kernel writes for it
mutant "xHCI: a transfer TRB's buffer is not checked" \
  "((ty == tNormal || ty == tData) && !xIdt control && xDataOk j cs p (xLen status))" "((ty == tNormal || ty == tData) && !xIdt control)"
mutant "xHCI: a buffer needs only the read right, whichever way the data goes" \
  "ltB a 1099511627776 && dmaOk j cs a n true && dmaOk j cs a n false" "ltB a 1099511627776 && dmaOk j cs a n false"
mutant "xHCI: a Link TRB may point anywhere" \
  "p % 16 == 0 && (if cmd then xInCmd p else xInRings p) && xIntr status == 0" "p % 16 == 0 && true && xIntr status == 0"
mutant "xHCI: a Link TRB on the command ring may point into the transfer rings" \
  "p % 16 == 0 && (if cmd then xInCmd p else xInRings p) && xIntr status == 0" "p % 16 == 0 && (xInCmd p || xInRings p) && xIntr status == 0"
mutant "xHCI: the last TRB of a ring may be any TRB" \
  "  if xLast k then ty == tLink && p == (if cmd then xCmd else xRings) && status == 0" "  if false then ty == tLink && p == (if cmd then xCmd else xRings) && status == 0"
mutant "xHCI: the guard written first is the new control word" \
  "  if xLast k then control
  else (if ltB k xCmdTrbs then tNoOpCmd else tNoOp) * 1024 + (1 - control % 2)" "  control"
mutant "xHCI: a command may name any input context" \
  "((ty == tAddress || ty == tConfigure || ty == tEvaluate) && xIsInput p)" "((ty == tAddress || ty == tConfigure || ty == tEvaluate) && true)"
mutant "xHCI: Set TR Dequeue Pointer with a stream" \
  "(ty == tSetDeq && ltB (p % 16) 2 && xInRings (p - p % 16) && status / 65536 == 0)" "(ty == tSetDeq && xInRings (p - p % 16))"
mutant "xHCI: Get Port Bandwidth, which writes where it is told, is allowed" \
  "    ty == tResetDevice || ty == tNoOpCmd ||" "    ty == tResetDevice || ty == tNoOpCmd || ty == 21 ||"
mutant "xHCI: isoch TRBs, unchecked, are allowed" \
  "     ty == tStatus || ty == tEventData || ty == tNoOp)" "     ty == tStatus || ty == tEventData || ty == tNoOp || ty == 5)"
mutant "xHCI: a Setup Stage TRB without its data in the TRB" \
  "(ty == tSetup && xIdt control && xLen status == 8)" "(ty == tSetup && xLen status == 8)"
mutant "xHCI: a transfer TRB may report to an interrupter with no event ring" \
  "  xIntr status == 0 &&
    (((ty == tNormal" "  true &&
    (((ty == tNormal"
mutant "xHCI: an endpoint context may have streams" \
  "then lo / 1024 % 32 == 0 && ltB (hi % 16) 2 && xInRings (hi - hi % 16)" "then ltB (hi % 16) 2 && xInRings (hi - hi % 16)"
mutant "xHCI: an endpoint context's transfer ring is not checked" \
  "then lo / 1024 % 32 == 0 && ltB (hi % 16) 2 && xInRings (hi - hi % 16)" "then lo / 1024 % 32 == 0"
mutant "xHCI: a slot context may name another interrupter" \
  "    (if c == 1 && u == 0 then xIntr (hi % 4294967296) == 0" "    (if c == 1 && u == 0 then true"
mutant "xHCI: an input context write past a context's first 32 bytes" \
  "ltB z (xInputs * pageSize) && z % 16 == 0 && ltB u 2 && ltB c 33 &&" "ltB z (xInputs * pageSize) && z % 16 == 0 && ltB u 4 && ltB c 33 &&"
mutant "xHCI: USBCMD's Run/Stop through a plain write" \
  "    if o == 0 then v % 2 == 0 && v / 16 % 64 == 0 && ltB v 2048" "    if o == 0 then v / 16 % 64 == 0 && ltB v 2048"
mutant "xHCI: USBCMD's save and restore state" \
  "    if o == 0 then v % 2 == 0 && v / 16 % 64 == 0 && ltB v 2048" "    if o == 0 then v % 2 == 0 && ltB v 2048"
mutant "xHCI: DCBAAP set unchecked" \
  "    else if o == 0x04 || o == 0x14 || o == 0x38 then ltB v 4294967296" "    else if o == 0x04 || o == 0x14 || o == 0x38 || o == 0x30 then ltB v 4294967296"
mutant "xHCI: CRCR set unchecked" \
  "    else if o == 0x18 then ltB (v % 64) 8 && xInCmd (v - v % 64)" "    else if o == 0x18 then true"
mutant "xHCI: ERDP set unchecked" \
  "    else if o == 0x38 then (v % 16 == 0 || v % 16 == 8) && xInEvents (v - v % 16)" "    else if o == 0x38 then true"
mutant "xHCI: ERSTBA writable" \
  "    if o == 0x20 || o == 0x24 then ltB v 4294967296" "    if o == 0x20 || o == 0x24 || o == 0x30 then ltB v 4294967296"
mutant "xHCI: a doorbell may start a stream" \
  "Nat.ble (v % 256) 31 && v / 256 == 0)" "Nat.ble (v % 256) 31)"
mutant "xHCI: port registers past the ports" \
  "    else Nat.ble 1024 o && ltB o (1024 + 16 * xPorts) && o % 4 == 0 && ltB v 4294967296" "    else Nat.ble 1024 o && o % 4 == 0 && ltB v 4294967296"
mutant "xHCI: the capability registers writable" \
  "  else if xSpace reg == 3 then
    o % 4 == 0" "  else if xSpace reg == 3 || xSpace reg == 0 then
    o % 4 == 0"
mutant "xHCI: run points the controller at the transfer rings as its command ring" \
  "xReply s t 3 xDcbaa (xCmd + 1) xErst xEvents" "xReply s t 3 xDcbaa (xRings + 1) xErst xEvents"
mutant "xHCI: a TRB slot past the end of the rings" \
  "        if ltB z xTrbs && xTrbOk s.cur t.caps z x status control then" "        if xTrbOk s.cur t.caps z x status control then"
mutant "xHCI: cache maintenance over any memory" \
  "        if ltB y 1048577 && xDataOk s.cur t.caps x y then xReply s t 6 x y 0 0" "        if ltB y 1048577 then xReply s t 6 x y 0 0"
mutant "xHCI: the xHCI memory given to the driver writable" \
  "def xhciCap : Cap := runCap xhciFirst xhciPages Rights.ro" "def xhciCap : Cap := runCap xhciFirst xhciPages Rights.rw"
mutant "xHCI: the driver's spare run still covers the xHCI memory" \
  "def sparePages (i : Nat) : Nat := if i = usbTask then 228 - xhciPages else 228" "def sparePages (i : Nat) : Nat := if i = usbTask then 1024 - 28 else 228"
mutant "xHCI: manifest gives mallory the xHCI memory" \
  "| 2 => snoc (frameCaps 2) (epCap 0 false true false 2)" "| 2 => snoc (snoc (frameCaps 2) (epCap 0 false true false 2)) xhciCap"
mutant "xHCI: input contexts start with no transfer ring" \
  "∧ i % 8 = 1 ∧ 2 ≤ i % 512 / 8 ∧ i % 512 / 8 < 33 then xRings" "∧ i % 8 = 1 ∧ 2 ≤ i % 512 / 8 ∧ i % 512 / 8 < 33 then 0"
mutant "xHCI: the scratchpad array's entries past the twelfth are 0" \
  "  else if i < 512 then xScratch + (i - 256) % xScratchPages * pageSize" "  else if i < 256 + xScratchPages then xScratch + (i - 256) * pageSize
  else if i < 512 then 0"
mutant "xHCI: the command ring's last TRB is not a Link from boot" \
  "  else if i = 3 * 512 + 2 * (xCmdTrbs - 1) then xCmd" "  else if i = 3 * 512 + 2 * (xCmdTrbs - 1) then 0"

mutant "stop stops the slot after the one it names" \
  "          ret (setTask s k { u with status := .dead, result := .nil }) t (0 :: .nil)" "          ret (setTask s (k + 1) { u with status := .dead, result := .nil }) t (0 :: .nil)"

mutant "Security is given the time of day" \
  "  | 7 => snoc (frameCaps 7) (epCap 0 false true true 7)" "  | 7 => snoc (snoc (frameCaps 7) (epCap 0 false true true 7)) wallCap"
mutant "time sets the time of day" \
  "  ret s t (0 :: s.now :: ms ::" "  ret { s with wall := s.now } t (0 :: s.now :: ms ::"
mutant "an open slot may receive on the network endpoint" \
  "           (epCap 2 false true true 13)" "           (epCap 2 true true true 13)"
mutant "the scheduler ignores what the other cores run" \
  "def runnable (busy : List Nat) (ts : List Task) (j : Nat) : Bool := isReady ts j && !memNat j busy" "def runnable (busy : List Nat) (ts : List Task) (j : Nat) : Bool := isReady ts j"
mutant "enter forgets one core" \
  "def enter (s : KState) (c b0 b1 b2 : Nat) : KState := { s with cur := c, busy := b0 :: b1 :: b2 :: .nil }" "def enter (s : KState) (c b0 b1 b2 : Nat) : KState := { s with cur := c, busy := b0 :: b1 :: .nil }"
# fair receive (LeanOS/Fair.lean): a receive takes the waiting senders in turn
mutant "receive searches from task 0 again, as it used to" \
  "match findSender e s.tasks (lastServed s e + 1) (len s.tasks) with" "match findSender e s.tasks 0 (len s.tasks) with"
mutant "receive searches from the task it served last, not the one after" \
  "(lastServed s e + 1) (len s.tasks)" "(lastServed s e) (len s.tasks)"
mutant "receive looks at one task too few" \
  "(lastServed s e + 1) (len s.tasks) with" "(lastServed s e + 1) (len s.tasks - 1) with"
mutant "receive forgets whom it served" \
  "⟨serve (wakeSender m.call (setTask (setTask s j u') s.cur t') j) e j," "⟨wakeSender m.call (setTask (setTask s j u') s.cur t') j,"
mutant "receive remembers whom it served under the wrong endpoint" \
  "⟨serve (wakeSender m.call (setTask (setTask s j u') s.cur t') j) e j," "⟨serve (wakeSender m.call (setTask (setTask s j u') s.cur t') j) 0 j,"
mutant "the search for a sender skips every other task" \
  "    | none => findSender e ts (j + 1) fuel" "    | none => findSender e ts (j + 2) fuel"
# wake-ups run next (Proofs.lean), and running is fair (Fair.lean)
mutant "the scheduler ignores whom a wake-up chose" \
  "  if runnable s.busy s.tasks s.next then { s with cur := s.next, next := noTask }" "  if false then { s with cur := s.next, next := noTask }"
mutant "a wake-up's choice outlasts its pick" \
  "  if runnable s.busy s.tasks s.next then { s with cur := s.next, next := noTask }" "  if runnable s.busy s.tasks s.next then { s with cur := s.next }"
mutant "a wake-up's pick moves the round robin" \
  "  if runnable s.busy s.tasks s.next then { s with cur := s.next, next := noTask }" "  if runnable s.busy s.tasks s.next then { s with cur := s.next, next := noTask, turn := s.next }"
mutant "a wake-up's choice runs even on another core" \
  "  if runnable s.busy s.tasks s.next then { s with cur := s.next, next := noTask }" "  if isReady s.tasks s.next then { s with cur := s.next, next := noTask }"
mutant "the timer follows a wake-up's choice" \
  "  rotate { s with now := s.now + 1, tasks := wakeSleepers (s.now + 1) s.tasks }" "  schedule { s with now := s.now + 1, tasks := wakeSleepers (s.now + 1) s.tasks }"
mutant "the round robin searches from the running task, as it used to" \
  "  match findReady s.busy s.tasks (s.turn + 1) (len s.tasks) with" "  match findReady s.busy s.tasks (s.cur + 1) (len s.tasks) with"
mutant "the round robin forgets where it is" \
  "  | some j => { s with cur := j, turn := j }" "  | some j => { s with cur := j }"
mutant "the round robin looks at one task too few" \
  "  match findReady s.busy s.tasks (s.turn + 1) (len s.tasks) with" "  match findReady s.busy s.tasks (s.turn + 1) (len s.tasks - 1) with"
mutant "a send does not run the receiver next" \
  "                else ret (wake (setTask s j u') j) t (0 :: .nil)" "                else ret (setTask s j u') t (0 :: .nil)"
mutant "a call does not run the receiver" \
  "                  ⟨schedule (wake (setTask (setTask s j u') s.cur { t with status := .awaiting j, result := .nil }) j)," "                  ⟨schedule (setTask (setTask s j u') s.cur { t with status := .awaiting j, result := .nil }),"
mutant "a receive does not run the sender it woke next" \
  "def wakeSender (call : Bool) (s : KState) (j : Nat) : KState := if call then s else wake s j" "def wakeSender (call : Bool) (s : KState) (j : Nat) : KState := s"
mutant "a reply does not run the caller next" \
  "      | some u => ret (wake (setTask s j { u with status := .ready, result := 0 :: w0 :: w1 :: w2 :: .nil }) j) t'" "      | some u => ret (setTask s j { u with status := .ready, result := 0 :: w0 :: w1 :: w2 :: .nil }) t'"
mutant "a wake-up chooses the task after the one it woke" \
  "def wake (s : KState) (j : Nat) : KState := { s with next := j }" "def wake (s : KState) (j : Nat) : KState := { s with next := j + 1 }"
mutant "an interrupt waits for its holder's turn" \
  "  if runnable s.busy s.tasks j then { s with cur := j, next := s.cur } else wake s j" "  wake s j"
mutant "an interrupt forgets the task it took the core from" \
  "  if runnable s.busy s.tasks j then { s with cur := j, next := s.cur } else wake s j" "  if runnable s.busy s.tasks j then { s with cur := j } else wake s j"
mutant "an interrupt runs its holder even on another core" \
  "  if runnable s.busy s.tasks j then { s with cur := j, next := s.cur } else wake s j" "  if isReady s.tasks j then { s with cur := j, next := s.cur } else wake s j"
# the state's bounds (LeanOS/Bounds.lean): none of these may let a list in the state grow
mutant "map keeps the old mappings of the pages it maps" \
  "                                               (dropRange vpn count t.maps)," "                                               t.maps,"
mutant "derive ignores the limit of 64 capabilities" \
  "      if len t.caps < maxCaps then
        ret s { t with caps := snoc t.caps" "      if true then
        ret s { t with caps := snoc t.caps"
mutant "a grant ignores the limit of 64 capabilities" \
  "      if len u.caps < maxCaps then" "      if true then"
mutant "a call ignores the limit of 8 reply slots" \
  "  if len callers ≤ maxCallers then" "  if true then"
mutant "an interrupt that is already pending is queued again" \
  "  | none => if hasLine n s.pending then s else { s with pending := snoc s.pending n }" "  | none => { s with pending := snoc s.pending n }"
# the Ethernet port (LeanOS/Eth.lean)
mutant "eth lets the driver write a descriptor's address" \
  "  else if reg == 0x300C then ltB v 65536" "  else if reg == 0x2004 then ltB v 4294967296
  else if reg == 0x300C then ltB v 65536"
mutant "eth lets the driver move the receive ring" \
  "  else if reg == 0x300C then ltB v 65536" "  else if reg == 0x300C || reg == 0x3014 then ltB v 65536"
mutant "eth sends a frame longer than a packet buffer" \
  "def ethMaxFrame : Nat := 1518" "def ethMaxFrame : Nat := 4096"
mutant "eth sends from a buffer that is not there" \
  "        if ltB x ethTx && Nat.ble 14 y" "        if Nat.ble 14 y"
mutant "eth ignores the write check" \
  "        if ethWriteOk x y then ethReply s t 2 x y else" "        if ltB x 65536 then ethReply s t 2 x y else"
mutant "the packet buffers run a page past the driver's spare run" \
  "def ethPage : Nat := 148" "def ethPage : Nat := 153"
mutant "the packet buffers start in the xHCI memory" \
  "def ethPage : Nat := 148" "def ethPage : Nat := 932"
mutant "the packet buffers run on without end" \
  "ethBase + ethBufBytes * (k % (ethRx + ethTx))" "ethBase + ethBufBytes * k"
mutant "the board's capability drives the Ethernet port" \
  "    | .usbHost =>
      if op = 0 then
        if c.rights.r && x % 4 == 0 && ltB x 65536" "    | .usbHost | .board =>
      if op = 0 then
        if c.rights.r && x % 4 == 0 && ltB x 65536"
mutant_journal "the journal writes home before the commit" \
  "  jw J 0 (t.map Prod.snd) ++
    (J, .header t.length (t.map Prod.fst) (csum (t.map Prod.snd))) :: (t ++ (J, clean) :: .nil)" "  jw J 0 (t.map Prod.snd) ++ t ++
    (J, .header t.length (t.map Prod.fst) (csum (t.map Prod.snd))) :: (J, clean) :: .nil"
mutant_journal "the journal commits before its copies are written" \
  "  jw J 0 (t.map Prod.snd) ++
    (J, .header t.length (t.map Prod.fst) (csum (t.map Prod.snd))) :: (t ++ (J, clean) :: .nil)" "  (J, .header t.length (t.map Prod.fst) (csum (t.map Prod.snd))) :: (jw J 0 (t.map Prod.snd) ++
    (t ++ (J, clean) :: .nil))"
mutant_journal "recovery never finishes a committed change" \
  "    then upd (applyW (ts.zip (readJ d J 0 n)) d) J clean" "    then upd d J clean"
mutant_journal "recovery replays only the first block" \
  "    then upd (applyW (ts.zip (readJ d J 0 n)) d) J clean" "    then upd (applyW ((ts.zip (readJ d J 0 n)).take 1) d) J clean"

} | python3 test/mutants.py ${JOBS:-}
