/- Protocol examples with the same byte layout the C server supplies. Exercise
   edge records, path boundaries and the numeric opcodes at the exported interface. -/
import LeanOS.FileAccess

open LeanOS.FileAccess

private def zeros (n : Nat) : ByteArray := ⟨Array.replicate n 0⟩
private def path (s : String) : ByteArray := s.toUTF8 ++ zeros (201 - s.utf8ByteSize)
private def row (owner rights : UInt8) (s : String) : ByteArray :=
  ByteArray.mk #[owner, rights] ++ path s
private def table :=
  row 10 1 "notes" ++ row 11 3 "" ++ zeros (44*203) ++ row 10 2 "out" ++ row 10 3 "work"
private def ask (badge op : Word) (name : String) (dest := "") (acting : Word := 0) :=
  authorize table (path name) (path dest) badge acting op

#guard table.size == 48 * 203
#guard ask 10 1 "notes"
#guard ask 10 2 "notes/a"
#guard !(ask 10 7 "notes-old")
#guard !(ask 10 3 "notes/a")
#guard !(ask 10 2 "out")
#guard ask 10 8 "work/a" "out/b"
#guard !(ask 10 8 "notes/a" "work/b")
#guard !(ask 10 8 "work/a" "notes/b")
#guard ask 15 2 "bin/sh"
#guard !(ask 15 2 "binary")
#guard !(ask 15 3 "bin/sh")
#guard !(ask 17 2 "bin/sh")
#guard ask 0 2 "notes/a" "" 10
#guard !(ask 0 2 "notes/a" "" 12)
#guard ask 11 4 "private"
#guard whole table 11 && !whole table 10
#guard visible 10 10 && !visible 10 11 && !visible 0 0
#guard control table (path "notes") 0 10 15 (12 + 256) == 0
#guard control table (path "notes") 0 10 15 (12 + 512) == 10
#guard control table (path "notes") 0 10 15 (10 + 256) == 10
#guard control table (path "") 0 10 10 12 == 10
#guard control table (path "") 0 11 10 12 == 0
#guard control table (path "") 10 0 9 10 == 10
#guard control table (path "") 9 0 9 10 == 0
#guard control table (path "") 16 0 9 17 == 3
#guard control table (path "") 0 0 13 (10 + 10 * 256) == 3
#guard control table (path "") 0 0 13 (10 + 11 * 256) == 0
#guard control table (path "") 10 0 14 11 == 10
#guard actingSlot 0 == 0 && actingSlot 15 == 15 && actingSlot 16 == 0
