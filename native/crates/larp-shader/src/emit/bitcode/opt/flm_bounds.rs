//! Power-of-two exponent bounds for f32 values (the `sound` proof of FLM3).
//!
//! GPL-3.0-or-later adaptation of `larp-more-better` v0.6.1
//! (`crates/larp-shader/src/emit/bitcode/opt/flm_bounds.rs`), ported onto
//! Tequila's `bitcode::Module` IR (three-operand `Op::Bin`, `Bin::ExactAdd` /
//! `Bin::ExactMul`, no native `half`).
//!
//! Each f32 value (and each i32 holding f32 bits) gets an [`ExpBound`]: an
//! exponent `pos` with `v <= 2^pos` for its positive values, an exponent `neg`
//! with `-v <= 2^neg` for its negative values, and whether it may be NaN. Every
//! value the program reads (shader inputs, buffers, textures, constant
//! buffers, LDS) is unbounded: a bound only comes from constants and from
//! operations whose result is bounded whatever their inputs are (`saturate`,
//! `min`/`max` against a constant, integer conversions, `sin`/`cos`/`frac`).
//! The forward fixpoint widens a join that keeps growing to unbounded, so a
//! loop that doubles a value never passes for finite.
//!
//! Hardening against the reference: dx.op opcodes are recognised only on
//! `dx.op.*` callees, and the cross-lane wave reads that sum or scan
//! (`WaveActiveOp`, `WavePrefixOp`) stay unbounded.

use super::{Bin, Cast, Module, Op, Ty, TypeDef, V};

/// The side holds no value (every value is `<= 0` resp. `>= 0`).
const ZERO: i16 = -256;
/// The least exponent a side is clamped to (below the least f32 denormal).
const LEAST: i16 = -150;
/// The side may reach infinity.
const UNBOUNDED: i16 = 128;
/// A join growing more than this many times is widened to unbounded.
const WIDEN_AFTER: u8 = 3;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(super) struct ExpBound {
    pos: i16,
    neg: i16,
    nan: bool,
}

impl ExpBound {
    pub(super) const TOP: Self = Self {
        pos: UNBOUNDED,
        neg: UNBOUNDED,
        nan: true,
    };

    fn of(k: f32) -> Self {
        if k.is_nan() {
            return Self {
                pos: ZERO,
                neg: ZERO,
                nan: true,
            };
        }
        let e = ceil_exp(k.abs());
        if k.is_sign_negative() {
            Self {
                pos: ZERO,
                neg: e,
                nan: false,
            }
        } else {
            Self {
                pos: e,
                neg: ZERO,
                nan: false,
            }
        }
    }

    /// Neither NaN nor an infinity, whatever the program reads.
    pub(super) fn finite(self) -> bool {
        !self.nan && self.pos < UNBOUNDED && self.neg < UNBOUNDED
    }

    /// `|v| <= 2^e` for a finite value (`None` when not [`Self::finite`]).
    pub(super) fn magnitude_exp(self) -> Option<i16> {
        self.finite().then(|| self.magnitude().max(LEAST))
    }

    fn infinite(self) -> bool {
        self.pos == UNBOUNDED || self.neg == UNBOUNDED
    }

    fn magnitude(self) -> i16 {
        self.pos.max(self.neg)
    }

    fn join(self, o: Self) -> Self {
        Self {
            pos: self.pos.max(o.pos),
            neg: self.neg.max(o.neg),
            nan: self.nan || o.nan,
        }
    }

    fn negated(self) -> Self {
        Self {
            pos: self.neg,
            neg: self.pos,
            nan: self.nan,
        }
    }

    fn abs(self) -> Self {
        Self {
            pos: self.magnitude(),
            neg: ZERO,
            nan: self.nan,
        }
    }

    fn sides(self, f: impl Fn(i16) -> i16) -> Self {
        Self {
            pos: f(self.pos),
            neg: f(self.neg),
            nan: self.nan,
        }
    }

    fn add(self, o: Self) -> Self {
        let nan = self.nan
            || o.nan
            || (self.pos == UNBOUNDED && o.neg == UNBOUNDED)
            || (self.neg == UNBOUNDED && o.pos == UNBOUNDED);
        Self {
            pos: side_add(self.pos, o.pos),
            neg: side_add(self.neg, o.neg),
            nan,
        }
    }

    fn mul(self, o: Self) -> Self {
        Self {
            pos: side_mul(self.pos, o.pos).max(side_mul(self.neg, o.neg)),
            neg: side_mul(self.pos, o.neg).max(side_mul(self.neg, o.pos)),
            nan: self.nan || o.nan || self.infinite() || o.infinite(),
        }
    }

    /// DXIL `FMin` (IEEE `minNum`: a NaN operand gives the other one).
    fn min(self, o: Self) -> Self {
        let pos = match (self.nan, o.nan) {
            (false, false) => self.pos.min(o.pos),
            (true, false) => o.pos,
            (false, true) => self.pos,
            (true, true) => self.pos.max(o.pos),
        };
        Self {
            pos,
            neg: self.neg.max(o.neg),
            nan: self.nan && o.nan,
        }
    }

    /// DXIL `FMax` (IEEE `maxNum`).
    fn max(self, o: Self) -> Self {
        self.negated().min(o.negated()).negated()
    }

    /// DXIL `Saturate`: `[0, 1]`, NaN gives 0.
    fn saturated(self) -> Self {
        let pos = if self.pos == ZERO {
            ZERO
        } else {
            self.pos.min(0)
        };
        Self {
            pos,
            neg: ZERO,
            nan: false,
        }
    }

    fn widened(self, old: Self) -> Self {
        Self {
            pos: if self.pos > old.pos {
                UNBOUNDED
            } else {
                self.pos
            },
            neg: if self.neg > old.neg {
                UNBOUNDED
            } else {
                self.neg
            },
            nan: self.nan,
        }
    }
}

fn clamp_exp(e: i32) -> i16 {
    if e >= i32::from(UNBOUNDED) {
        UNBOUNDED
    } else {
        e.max(i32::from(LEAST)) as i16
    }
}

fn side_add(a: i16, b: i16) -> i16 {
    if a == ZERO {
        return b;
    }
    if b == ZERO {
        return a;
    }
    if a == UNBOUNDED || b == UNBOUNDED {
        return UNBOUNDED;
    }
    clamp_exp(i32::from(a.max(b)) + 1)
}

fn side_mul(a: i16, b: i16) -> i16 {
    if a == ZERO || b == ZERO {
        return ZERO;
    }
    if a == UNBOUNDED || b == UNBOUNDED {
        return UNBOUNDED;
    }
    clamp_exp(i32::from(a) + i32::from(b))
}

fn side_shift(a: i16, by: i32) -> i16 {
    match a {
        ZERO | UNBOUNDED => a,
        _ => clamp_exp(i32::from(a) + by),
    }
}

/// The least `e` with `m <= 2^e` (`m >= 0`).
fn ceil_exp(m: f32) -> i16 {
    if m == 0.0 {
        return ZERO;
    }
    if !m.is_finite() {
        return UNBOUNDED;
    }
    let bits = m.to_bits();
    let field = (bits >> 23) as i32;
    if field == 0 {
        return -126;
    }
    clamp_exp(field - 127 + i32::from(bits & 0x007f_ffff != 0))
}

/// The greatest `e` with `|m| >= 2^e`, for a normal `m`.
fn floor_exp(m: f32) -> Option<i32> {
    m.is_normal()
        .then(|| ((m.abs().to_bits() >> 23) as i32) - 127)
}

/// The least `l` with `e <= 2^l` (`e >= 1`).
fn ceil_log2(e: i16) -> i16 {
    let e = i32::from(e.max(1));
    (32 - (e - 1).leading_zeros()) as i16
}

impl Module {
    /// The dx.op opcode of a call instruction and its operands after the opcode
    /// (`None` for anything else, including calls of non-`dx.op` functions).
    pub(super) fn flm_dx(&self, i: u32) -> Option<(u64, &[V])> {
        let Op::Call(f, args) = &self.insts.get(i as usize)?.op else {
            return None;
        };
        if !self.funcs.get(*f as usize)?.name.starts_with("dx.op.") {
            return None;
        }
        let (_, code) = self.int_k(*args.first()?)?;
        Some((code, &args[1..]))
    }

    pub(super) fn flm_is_f32(&self, ty: Ty) -> bool {
        matches!(self.types.get(ty.0 as usize), Some(TypeDef::Float))
    }

    fn const_bound(&self, v: V) -> ExpBound {
        if let Some(k) = self.float_k(v) {
            return ExpBound::of(k);
        }
        match self.int_k(v) {
            Some((32, x)) => ExpBound::of(f32::from_bits(x as u32)),
            _ => ExpBound::TOP,
        }
    }

    fn bound_of(&self, v: V, st: &[Option<ExpBound>]) -> Option<ExpBound> {
        match v {
            V::Inst(i) => st.get(i as usize).copied().unwrap_or(Some(ExpBound::TOP)),
            V::Const(_) => Some(self.const_bound(v)),
            _ => Some(ExpBound::TOP),
        }
    }

    /// The settled bound of `v` (unbounded when nothing is known).
    pub(super) fn exp_bound(&self, v: V, st: &[Option<ExpBound>]) -> ExpBound {
        self.bound_of(v, st).unwrap_or(ExpBound::TOP)
    }

    /// `v` is a finite f32 whatever the program reads.
    pub(super) fn bounded_finite(&self, v: V, st: &[Option<ExpBound>]) -> bool {
        match v {
            V::Inst(i) => st
                .get(i as usize)
                .copied()
                .flatten()
                .is_some_and(ExpBound::finite),
            V::Const(_) => self.const_bound(v).finite(),
            _ => false,
        }
    }

    /// The bound of an i32 holding f32 bits.
    fn bits_bound(&self, i: usize, st: &[Option<ExpBound>]) -> Option<ExpBound> {
        let get = |v: V| self.bound_of(v, st);
        let k = |v: V| self.int_k(v).map(|(_, x)| x);
        Some(match &self.insts[i].op {
            Op::Cast(Cast::Bitcast, x) if self.flm_is_f32(self.type_of(*x)) => get(*x)?,
            Op::Bin(Bin::And, a, b) if k(*b) == Some(0x7fff_ffff) => get(*a)?.abs(),
            Op::Bin(Bin::And, a, b) if k(*a) == Some(0x7fff_ffff) => get(*b)?.abs(),
            Op::Bin(Bin::Xor, a, b) if k(*b) == Some(0x8000_0000) => get(*a)?.negated(),
            Op::Bin(Bin::Xor, a, b) if k(*a) == Some(0x8000_0000) => get(*b)?.negated(),
            Op::Bin(Bin::Or, a, b) if k(*b) == Some(0x8000_0000) => get(*a)?.abs().negated(),
            Op::Bin(Bin::Or, a, b) if k(*a) == Some(0x8000_0000) => get(*b)?.abs().negated(),
            Op::Bin(Bin::Xor | Bin::Or, a, b) if k(*b) == Some(0) => get(*a)?,
            Op::Bin(Bin::Xor | Bin::Or, a, b) if k(*a) == Some(0) => get(*b)?,
            Op::Call(..) => match self.flm_dx(i as u32) {
                // A lane's value read by another lane: bounded as every lane's is.
                Some((117 | 118 | 122 | 123, [x, ..]))
                    if self.int_bits(self.type_of(*x)) == Some(32) =>
                {
                    get(*x)?
                }
                _ => ExpBound::TOP,
            },
            _ => ExpBound::TOP,
        })
    }

    fn float_bound(&self, i: usize, st: &[Option<ExpBound>]) -> Option<ExpBound> {
        let get = |v: V| self.bound_of(v, st);
        Some(match &self.insts[i].op {
            Op::Bin(Bin::Add | Bin::ExactAdd, a, b) => get(*a)?.add(get(*b)?),
            Op::Bin(Bin::Sub, a, b) => get(*a)?.add(get(*b)?.negated()),
            Op::Bin(Bin::Mul | Bin::ExactMul, a, b) => get(*a)?.mul(get(*b)?),
            Op::Bin(Bin::SDiv, a, b) => match self.float_k(*b).and_then(floor_exp) {
                Some(f) => {
                    let q = get(*a)?.sides(|s| side_shift(s, -f));
                    if self.float_k(*b).is_some_and(|k| k < 0.0) {
                        q.negated()
                    } else {
                        q
                    }
                }
                None => ExpBound::TOP,
            },
            Op::Cast(Cast::Bitcast, x) if self.int_bits(self.type_of(*x)) == Some(32) => get(*x)?,
            Op::Cast(Cast::UiToFp, x) => match self.int_bits(self.type_of(*x)) {
                Some(w) => ExpBound {
                    pos: clamp_exp(w as i32),
                    neg: ZERO,
                    nan: false,
                },
                None => ExpBound::TOP,
            },
            Op::Cast(Cast::SiToFp, x) => match self.int_bits(self.type_of(*x)) {
                Some(w) => {
                    let e = clamp_exp(w as i32 - 1);
                    ExpBound {
                        pos: e,
                        neg: e,
                        nan: false,
                    }
                }
                None => ExpBound::TOP,
            },
            Op::Call(..) => {
                let Some((code, args)) = self.flm_dx(i as u32) else {
                    return Some(ExpBound::TOP);
                };
                match (code, args) {
                    // FAbs
                    (6, [x]) => get(*x)?.abs(),
                    // Saturate
                    (7, [x]) => get(*x)?.saturated(),
                    // Cos, Sin
                    (12 | 13, [x]) => {
                        let x = get(*x)?;
                        ExpBound {
                            pos: 1,
                            neg: 1,
                            nan: x.nan || x.infinite(),
                        }
                    }
                    // Frc
                    (22, [x]) => {
                        let x = get(*x)?;
                        ExpBound {
                            pos: 1,
                            neg: ZERO,
                            nan: x.nan || x.infinite(),
                        }
                    }
                    // Round_ne / _ni / _pi / _z
                    (26..=29, [x]) => get(*x)?.sides(|s| if s == ZERO { ZERO } else { s.max(0) }),
                    // Exp (base 2)
                    (21, [x]) => {
                        let x = get(*x)?;
                        let pos = match x.pos {
                            ZERO => 1,
                            p if p < 0 => 2,
                            p if p <= 6 => (1 << p) + 1,
                            _ => UNBOUNDED,
                        };
                        ExpBound {
                            pos,
                            neg: ZERO,
                            nan: x.nan,
                        }
                    }
                    // Log (base 2): log2(0) is -inf, a negative operand NaN.
                    (23, [x]) => {
                        let x = get(*x)?;
                        let pos = if x.pos == UNBOUNDED {
                            UNBOUNDED
                        } else {
                            ceil_log2(x.pos) + 1
                        };
                        ExpBound {
                            pos,
                            neg: UNBOUNDED,
                            nan: x.nan || x.neg != ZERO,
                        }
                    }
                    // Sqrt
                    (24, [x]) => {
                        let x = get(*x)?;
                        let pos = match x.pos {
                            ZERO | UNBOUNDED => x.pos,
                            p => clamp_exp(i32::from(p).div_euclid(2) + 2),
                        };
                        ExpBound {
                            pos,
                            neg: ZERO,
                            nan: x.nan || x.neg != ZERO,
                        }
                    }
                    // Rsqrt: rsqrt(0) is +inf.
                    (25, [x]) => {
                        let x = get(*x)?;
                        ExpBound {
                            pos: UNBOUNDED,
                            neg: ZERO,
                            nan: x.nan || x.neg != ZERO,
                        }
                    }
                    (35, [a, b]) => get(*a)?.max(get(*b)?),
                    (36, [a, b]) => get(*a)?.min(get(*b)?),
                    // FMad (fused or not: the bound holds for both roundings)
                    (46, [a, b, c]) => get(*a)?.mul(get(*b)?).add(get(*c)?),
                    // Derivatives: a difference of two lanes' values.
                    (83..=86, [x, ..]) => {
                        let x = get(*x)?;
                        x.add(x.negated())
                    }
                    // WaveReadLaneAt, WaveReadLaneFirst, QuadReadLaneAt, QuadOp
                    (117 | 118 | 122 | 123, [x, ..]) => get(*x)?,
                    _ => ExpBound::TOP,
                }
            }
            _ => ExpBound::TOP,
        })
    }

    fn inst_bound(&self, i: usize, st: &[Option<ExpBound>]) -> Option<ExpBound> {
        let ty = self.insts[i].ty;
        let float = self.flm_is_f32(ty);
        if !float && self.int_bits(ty) != Some(32) {
            return Some(ExpBound::TOP);
        }
        match &self.insts[i].op {
            Op::Phi(inc) => inc
                .iter()
                .filter_map(|&(x, _)| self.bound_of(x, st))
                .reduce(ExpBound::join),
            Op::Select(_, a, b) => Some(self.bound_of(*a, st)?.join(self.bound_of(*b, st)?)),
            _ if float => self.float_bound(i, st),
            _ => self.bits_bound(i, st),
        }
    }

    /// The forward fixpoint of [`ExpBound`]s over the reached blocks, in
    /// reverse postorder. An instruction left `None` was never reached; one
    /// that did not settle within the iteration budget makes every bound
    /// unbounded.
    pub(super) fn exp_bounds(&self) -> Vec<Option<ExpBound>> {
        let n = self.insts.len();
        let mut st: Vec<Option<ExpBound>> = vec![None; n];
        if self.blocks.is_empty() {
            return st;
        }
        let order = self.dominator_tree().order;
        let phis: usize = order.iter().map(|&b| self.blocks[b].phis.len()).sum();
        let mut bumps = vec![0u8; n];
        for _ in 0..(64 + 8 * phis) {
            let mut changed = false;
            for &b in &order {
                let blk = &self.blocks[b];
                for &i in blk.phis.iter().chain(&blk.body) {
                    let idx = i as usize;
                    let Some(new) = self.inst_bound(idx, &st) else {
                        continue;
                    };
                    let next = match st[idx] {
                        None => new,
                        Some(old) => {
                            let grown = old.join(new);
                            if grown != old && matches!(self.insts[idx].op, Op::Phi(_)) {
                                bumps[idx] = bumps[idx].saturating_add(1);
                                if bumps[idx] > WIDEN_AFTER {
                                    grown.widened(old)
                                } else {
                                    grown
                                }
                            } else {
                                grown
                            }
                        }
                    };
                    if st[idx] == Some(next) {
                        continue;
                    }
                    st[idx] = Some(next);
                    changed = true;
                }
            }
            if !changed {
                return st;
            }
        }
        vec![Some(ExpBound::TOP); n]
    }
}

/// Builders and a small float interpreter shared by the FLM3 tests.
