/-
The Pi 4's Ethernet port: what its controller can touch.

The GENET v5 controller reads and writes RAM at the addresses in its descriptors, and has no
IOMMU. Its descriptors are registers of its own (256 to receive from 0x2000, 256 to send from
0x4000, 12 bytes each: length and status, then the address), and so are the registers that say
which descriptors each ring uses (0x2C00 to 0x304F and 0x4C00 to 0x504F). `sysEth` in
`LeanOS/Kernel.lean` never lets the driver write any of them but one packet count. The
machine layer (`arch/genet.c`) writes the descriptors, only ever with `ethBuf k`, and never
with a length past `ethBufBytes`.

`Access` lists the memory each request lets the controller (or, for the cache maintenance,
the machine layer) touch. The theorems: it is always one of the packet buffers, which are the
USB driver's own frames, in its spare run, apart from each other and from the xHCI memory; the driver writes no
register that holds an address or places a ring; and only the USB driver asks for any of it.
-/
import LeanOS.Xhci

namespace LeanOS

/-- The number of packet buffers. -/
def ethBufs : Nat := ethRx + ethTx

/-- Bytes of memory a request lets the controller touch: a start and a length. -/
structure EthAccess where
  start : Nat
  bytes : Nat

/-- What an Ethernet request of the machine layer touches. Reading or writing a register the
driver may write touches no memory by itself; sending reads the frame's bytes in transmit
buffer `a`; op 4 cleans receive buffer `a`; op 5 points every descriptor at a buffer, so
from then on the controller may write any receive buffer and read any transmit buffer, up
to its whole length. -/
def ethAccessesOf (op a b : Nat) : List EthAccess :=
  if op = 3 then [⟨ethBuf (ethRx + a), b⟩]
  else if op = 4 then [⟨ethBuf a, ethBufBytes⟩]
  else if op = 5 then (List.range 256).map fun k => ⟨ethBuf k, ethBufBytes⟩
  else []

def ethAccesses (r : Reply) : List EthAccess := ethAccessesOf r.devOp r.usbA r.usbB

/-- A register that holds a DMA address or says where a ring is: every descriptor, and every
ring and DMA control register but the count of packets taken off the receive ring. -/
def EthPlaces (reg : Nat) : Prop := 0x2000 ≤ reg ∧ reg < 0x6000 ∧ reg ≠ 0x300C

/-! ## Where the buffers are -/

theorem ethBuf_in (k : Nat) : ethBase ≤ ethBuf k ∧ ethBuf k + ethBufBytes ≤ ethBase + ethBufs * ethBufBytes := by
  unfold ethBuf ethBufs ethBufBytes ethRx ethTx
  omega

/-- Two packet buffers never overlap. -/
theorem ethBuf_apart {j k : Nat} (hj : j < ethBufs) (hk : k < ethBufs) (h : j ≠ k) :
    ethBuf j + ethBufBytes ≤ ethBuf k ∨ ethBuf k + ethBufBytes ≤ ethBuf j := by
  unfold ethBuf ethBufs ethBufBytes ethRx ethTx at *
  omega

/-- A frame of the USB driver's spare run, which its first capabilities give it (`frameCaps`). -/
def UsbSpare (f : Nat) : Prop :=
  framesPerTask * usbTask + 28 ≤ f ∧ f < framesPerTask * usbTask + 28 + sparePages usbTask

/-- Memory the Ethernet controller may touch: the USB driver's own frames, in its spare run,
outside the xHCI memory. -/
def EthAllowed (a : EthAccess) : Prop :=
  ∀ x, a.start ≤ x → x < a.start + a.bytes →
    frameBase ≤ x ∧ owner ((x - frameBase) / pageSize) = usbTask ∧
      UsbSpare ((x - frameBase) / pageSize) ∧ ¬ XhciFrame ((x - frameBase) / pageSize)

theorem ethBuf_allowed (k n : Nat) (hn : n ≤ ethBufBytes) : EthAllowed ⟨ethBuf k, n⟩ := by
  intro x h1 h2
  have h := ethBuf_in k
  dsimp only at h1 h2
  simp only [ethBase, ethBufs, ethBufBytes, ethRx, ethTx, ethPage, frameBase, framesPerTask, usbTask, pageSize] at h hn
  refine ⟨by simp only [frameBase]; omega, ?_, ?_, ?_⟩
  · unfold owner
    rw [ite_eq_left (by simp only [pageSize, frameBase, framesPerTask, poolFrames, maxTasks]; omega)]
    simp only [pageSize, frameBase, framesPerTask, usbTask]; omega
  · have hs : sparePages usbTask = 164 := by decide
    unfold UsbSpare
    rw [hs]
    simp only [pageSize, frameBase, framesPerTask, usbTask]; omega
  · unfold XhciFrame
    simp only [xhciFirst, xhciPages, pageSize, frameBase, framesPerTask, usbTask]; omega

/-! ## What the driver may ask -/

theorem ltB_spec {a b : Nat} (h : ltB a b = true) : a < b := by
  unfold ltB at h
  rcases Nat.lt_or_ge a b with h' | h'
  · exact h'
  · rw [Nat.ble_eq_true_of_le h'] at h; exact absurd h (by decide)

/-- What each Ethernet request carries, as the kernel checked it. -/
def EthReq (op a b : Nat) : Prop :=
  op = 0 ∨ (op = 1 ∧ a % 4 = 0 ∧ a < 65536) ∨ (op = 2 ∧ ethWriteOk a b = true) ∨
    (op = 3 ∧ a < ethTx ∧ b ≤ ethMaxFrame) ∨ (op = 4 ∧ a < ethRx) ∨ op = 5

theorem sysEth_req (s : KState) (t : Task) (ci op x y : Nat) :
    EthReq (sysEth s t ci op x y).devOp (sysEth s t ci op x y).usbA (sysEth s t ci op x y).usbB := by
  generalize hr : sysEth s t ci op x y = r
  unfold sysEth ethReply usbReply at hr
  repeat' split at hr
  all_goals subst hr
  all_goals first
    | exact Or.inl rfl
    | (rename_i h; simp only [Bool.and_eq_true, beq_iff_eq] at h
       exact Or.inr (Or.inl ⟨rfl, h.1.2, ltB_spec h.2⟩))
    | (rename_i h; exact Or.inr (Or.inr (Or.inl ⟨rfl, h⟩)))
    | (rename_i h; simp only [Bool.and_eq_true, Nat.ble_eq] at h
       exact Or.inr (Or.inr (Or.inr (Or.inl ⟨rfl, ltB_spec h.1.1, h.2⟩))))
    | (rename_i h; exact Or.inr (Or.inr (Or.inr (Or.inr (Or.inl ⟨rfl, ltB_spec h⟩)))))
    | exact Or.inr (Or.inr (Or.inr (Or.inr (Or.inr rfl))))

/-- Only `eth` and `random` use `Reply.devOp`. -/
theorem runCall_dev {s : KState} {t : Task} {num a0 a1 a2 a3 a4 : Nat}
    (h : (runCall s t num a0 a1 a2 a3 a4).devOp ≠ 0) :
    runCall s t num a0 a1 a2 a3 a4 = sysEth s t a0 a1 a2 a3 ∨
      runCall s t num a0 a1 a2 a3 a4 = sysRandom s t := by
  unfold runCall at h ⊢
  split at h
  all_goals first
    | exact Or.inl rfl
    | exact Or.inr rfl
    | (exfalso; apply h
       first
        | rfl
        | (first
            | unfold sysWrite | unfold sysMap | unfold sysUnmap | unfold sysDerive
            | unfold sysCapInfo | unfold sysSend | unfold sysRecv | unfold sysReply
            | unfold sysIrqWait | unfold sysIrqAck | unfold sysBootInfo | unfold sysStart
            | unfold sysDrop | unfold sysBlock | unfold sysSleep | unfold sysPower
            | unfold sysBoard | unfold sysStop | unfold sysSetWall | unfold sysTime
           repeat' (first | split | dsimp only)
           all_goals rfl)
        | (obtain ⟨r, a, b, c, d, o, -, h⟩ := sysXhci_shape s t a0 a1 a2 a3 a4
           rw [h]; rfl)
        | (unfold sysUsb usbReply
           split
           · rfl
           · split
             all_goals first
               | rfl
               | simp only [apply_ite Reply.devOp, ret, ite_self]))

theorem dev_pos {s : KState} {num a0 a1 a2 a3 a4 : Nat}
    (h : (syscall s num a0 a1 a2 a3 a4).devOp ≠ 0) :
    ∃ t, nth? s.tasks s.cur = some t ∧
      (syscall s num a0 a1 a2 a3 a4 = sysEth s t a0 a1 a2 a3 ∨ syscall s num a0 a1 a2 a3 a4 = sysRandom s t) := by
  unfold syscall at *
  split at *
  · exact absurd rfl h
  · rename_i t ht
    refine ⟨t, ht, ?_⟩
    split at *
    · exact runCall_dev h
    · exact absurd rfl h

/-! ## The theorems -/

/-- **Only the USB driver reaches the Ethernet controller**, through the USB capability that
only it holds: every request in `Reply.devOp` but the one for random numbers (6) is its. -/
theorem only_usb_driver_drives_eth {s : KState} (hr : Reachable s) {num a0 a1 a2 a3 a4 : Nat}
    (h : (syscall s num a0 a1 a2 a3 a4).devOp ≠ 0) (h6 : (syscall s num a0 a1 a2 a3 a4).devOp ≠ 6) :
    s.cur = usbTask := by
  obtain ⟨t, ht, heq | heq⟩ := dev_pos h
  · rw [heq] at h
    unfold sysEth at h
    split at h
    · exact absurd rfl h
    · rename_i c hc
      split at h
      · rename_i hu
        obtain ⟨c0, hc0, ho⟩ := ((reachable_inv hr).tasks _ t ht).caps c (nth?_mem hc) |>.usb hu
        have hj := (reachable_inv hr).lt ht
        have := manifestAll_spec (p := fun j c => match c.obj with
          | .usbHost => j == usbTask
          | _ => true) (by decide) hj hc0
        simpa [ho] using this
      · exact absurd rfl h
  · rw [heq] at h6; exact absurd rfl h6

/-- What any system call asks of the Ethernet controller has been checked (or it is the
request for random numbers). -/
theorem eth_req (s : KState) (num a0 a1 a2 a3 a4 : Nat) :
    let r := syscall s num a0 a1 a2 a3 a4
    EthReq r.devOp r.usbA r.usbB ∨ r.devOp = 6 := by
  dsimp only
  by_cases h : (syscall s num a0 a1 a2 a3 a4).devOp = 0
  · exact Or.inl (Or.inl h)
  · obtain ⟨t, -, heq | heq⟩ := dev_pos h
    · rw [heq]; exact Or.inl (sysEth_req ..)
    · rw [heq]; exact Or.inr rfl

/-- **The Ethernet controller only ever touches the USB driver's own memory.** Whatever
system call a task makes, in any state, the memory it lets the controller read or write is
in the packet buffers: the USB driver's own frames, and never the xHCI memory. -/
theorem eth_dma_own_memory (s : KState) (num a0 a1 a2 a3 a4 : Nat) :
    ∀ a ∈ ethAccesses (syscall s num a0 a1 a2 a3 a4), EthAllowed a := by
  intro a ha
  unfold ethAccesses ethAccessesOf at ha
  rcases eth_req s num a0 a1 a2 a3 a4 with (h | ⟨h, -⟩ | ⟨h, -⟩ | ⟨h, -, hb⟩ | ⟨h, -⟩ | h) | h <;>
    simp [h] at ha
  · subst ha
    exact ethBuf_allowed _ _ (Nat.le_trans hb (by decide))
  · subst ha
    exact ethBuf_allowed _ _ (Nat.le_refl _)
  · obtain ⟨k, -, rfl⟩ := ha
    exact ethBuf_allowed _ _ (Nat.le_refl _)

/-- **The driver never writes an address into the controller.** A register write the kernel
passes on is never to a descriptor, nor to a register that says where a ring is. -/
theorem eth_no_address_writes (s : KState) (num a0 a1 a2 a3 a4 : Nat)
    (h : (syscall s num a0 a1 a2 a3 a4).devOp = 2) :
    ¬ EthPlaces (syscall s num a0 a1 a2 a3 a4).usbA := by
  have hw : ethWriteOk (syscall s num a0 a1 a2 a3 a4).usbA (syscall s num a0 a1 a2 a3 a4).usbB = true := by
    rcases eth_req s num a0 a1 a2 a3 a4 with (h' | ⟨h', -⟩ | ⟨-, h'⟩ | ⟨h', -⟩ | ⟨h', -⟩ | h') | h'
    all_goals first | exact h' | omega
  unfold ethWriteOk at hw
  unfold EthPlaces
  split at hw
  · rename_i hr; simp at hr; omega
  · split at hw
    · rename_i hr; simp at hr; omega
    · exact absurd hw (by decide)

/-- `random` changes nothing but the caller's result registers, and asks only for random
numbers. -/
theorem random_only_results (s : KState) (t : Task) :
    (sysRandom s t).state = setTask s s.cur { t with result := 0 :: .nil } ∧ (sysRandom s t).devOp = 6 :=
  ⟨rfl, rfl⟩

end LeanOS
