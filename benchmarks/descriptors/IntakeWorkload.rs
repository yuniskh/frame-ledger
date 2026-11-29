use super::{Picked, batch::{Op, Ops}};
use std::{hint::black_box, time::Instant};

#[derive(Clone, Copy)]
struct Write {
    slot: u32,
    key: usize,
    range: [u64; 2],
    record: [u32; 3],
    operation: u32,
}

fn write(slot: u32, key: usize, range: [u64; 2], record: [u32; 3], operation: u32) -> Write {
    Write { slot, key, range, record, operation }
}

fn initial(slot: u32) -> Write {
    let key = slot as usize % 5_417;
    let from = key as u64 * 8192 + u64::from(slot % 113) * 16;
    write(slot, key, [from, from + 128], [1, slot % 9_351, 1], 0)
}

fn apply(w: Write, ops: &mut Ops<u32>, picked: &mut Picked<u32>) {
    let e = (w.slot % 7 != 0).then_some(w.record[1]);
    let op = match w.operation {
        1 => Op::Orphan(w.slot, w.record, e),
        2 => Op::Forget(w.slot),
        _ => Op::Keep {slot: w.slot, key: w.key, copy: w.key as u32, range: w.range, record: w.record, entry: e},
    };
    ops.note(op, picked);
}

fn changes(total: u32, count: u32, round: u32, profile: &str) -> Vec<Write> {
    // The real pass hands increasing slot IDs to the serial intake.
    let mut writes = Vec::with_capacity(count as usize);
    for i in 0..count {
        let slot = ((u64::from(i) * u64::from(total) / u64::from(count) + u64::from(round) * 31) % u64::from(total)) as u32;
        let mut w = initial(slot);
        let rate = (slot.wrapping_mul(4177) ^ round.wrapping_mul(5323)) % 100;
        let rebind = match profile {"same" | "span" | "record" => 0, "light" => 8, "mixed" => 44, "heavy" => 89, "rebind" => 100, _ => panic!("unknown profile")};
        if rate < rebind {
            w.key = (w.key + 1 + round as usize * 3) % 5_417;
            w.range = [w.key as u64 * 8192, w.key as u64 * 8192 + u64::from(16 + slot % 111)];
        } else if profile == "span" || (profile != "same" && profile != "record" && rate < 94) {
            w.range[0] += u64::from(round % 6) * 16;
            w.range[1] += u64::from(round % 13) * 16;
        }
        if profile != "same" && (profile == "record" || rate < 89) {
            w.record = [1, (slot + round.wrapping_mul(343)) % 9973, round + 2];
        }
        if matches!(profile, "light" | "mixed" | "heavy") && rate >= 96 {
            w.operation = if rate >= 98 {2} else {1};
        }
        writes.push(w);
    }
    writes.sort_unstable_by_key(|w| w.slot);
    writes
}

pub fn time(count: u32, profile: &str, rounds: u32) -> u128 {
    let mut picked = Picked::<u32>::new(false);
    let mut seed = Ops::new(true, 83200);
    for slot in 0..83200 { apply(initial(slot), &mut seed, &mut picked); }
    seed.finish(&mut picked);
    let mut elapsed = 0;
    for round in 0..rounds + 3 {
        let writes = changes(83_200, count, round, profile);
        let mut ops = Ops::new(true, writes.len());
        for w in writes { apply(w, &mut ops, &mut picked); }
        let start = Instant::now();
        ops.finish(black_box(&mut picked));
        let ns = start.elapsed().as_nanos();
        if round >= 3 {elapsed += ns;}
        picked.for_each_span(|copy, a, b| {black_box((copy, a, b));});
    }
    elapsed
}

fn snapshot(p: &mut Picked<u32>) -> Vec<u64> {
    let mut words = vec![p.slots.len() as u64, p.orphans.len() as u64, p.copies.len() as u64, p.by_entry.len() as u64];
    for (&id, s) in &p.slots {
        words.extend([u64::from(id), s.copy as u64, s.from, s.to]);
        words.extend(s.record.map(u64::from));
    }
    for (&s, r) in &p.orphans {words.push(u64::from(s)); words.extend(r.map(u64::from));}
    let mut keys: Vec<_> = p.copies.keys().copied().collect();
    keys.sort_unstable();
    for key in keys {
        let copy = &p.copies[&key];
        words.extend([key as u64, copy.copy as u64, copy.stale as u64, copy.from, copy.to, copy.slots.len() as u64]);
        let mut members: Vec<_> = copy.slots.iter().copied().map(u64::from).collect();
        members.sort_unstable();
        words.extend(members);
    }
    let mut entries: Vec<_> = p.by_entry.keys().copied().collect();
    entries.sort_unstable();
    for key in entries {
        let refs = &p.by_entry[&key];
        words.extend([u64::from(key), refs.len() as u64]);
        words.extend(refs.iter().copied().map(u64::from));
    }
    let mut spans = Vec::new();
    p.for_each_span(|id, a, b| spans.push((u64::from(*id), a, b)));
    spans.sort_unstable();
    for (s, a, b) in spans { words.extend([s, a, b]); }
    words
}

pub fn audit(full: bool, batched: bool) -> Vec<Vec<u64>> {
    let mut p = Picked::<u32>::new(full);
    let mut result = Vec::new();
    // Include repeated slot writes before finish, orphan/forget/insertion, changed
    // generations, bound expansion and contraction and disappearance of the last owner.
    for round in 0..39 {
        let mut ops = Ops::new(batched, 1000);
        let mut updates = changes(353, 321, round, ["same","rebind","heavy","span","mixed","record","light"][round as usize % 7]);
        for w in &mut updates {w.key %= 25;}
        if round % 2 == 0 {updates.reverse();}
        for w in updates {
            apply(w, &mut ops, &mut p);
            if w.slot % 9 == 0 {
                apply(Write { operation: 1, ..w }, &mut ops, &mut p);
                if w.slot % 3 == 0 {apply(w, &mut ops, &mut p);}
            }
        }
        ops.finish(&mut p);
        result.push(snapshot(&mut p));
        let freed = (38..67).map(|n| (n * 7 + round) % 129).collect::<Vec<_>>();
        p.note_forgotten(Some(&freed));
        let due = p.plan_in_ranges(vec![133, 122], || (0..353).collect(), |s| Some(initial(s).record), |r| Some(r[1]), None);
        result.push(due.into_iter().map(u64::from).collect());
        result.push(snapshot(&mut p));
    }
    result
}
