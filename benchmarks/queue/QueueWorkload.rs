// Compiled inside the real TextureQueue module by Test-TextureQueue.ps1.
use std::sync::atomic::AtomicUsize;
use std::sync::{Arc, Mutex};
use std::time::Instant;

struct Probe {
    textures: Mutex<TextureQueue>,
    due_hints: [AtomicUsize; 3],
}

// The builder appends the renderer's unmodified HostHeap::texture_slots_due implementation to Probe.

fn install(queue: &mut TextureQueue, index: u32, rank: usize, due: usize, waiting: usize, partial: usize, offset: u64) {
    let deadline = if rank < due { 25 } else { 250 } + offset;
    queue.written(index, 10, deadline, false);
    let write = queue.writes;
    if rank < waiting {
        queue.later(index, write, deadline - 1, 1);
    } else if rank < waiting + partial {
        queue.partly(index, write, deadline, 512);
    }
}

pub fn run() {
    let indexed = due_index::on();
    let (count, due, waiting, partial, churn, iterations, spread, limit): (usize, usize, usize, usize, usize, usize, usize, usize) = {
        let a: Vec<usize> = std::env::args().skip(1).map(|s| s.parse().unwrap()).collect();
        (a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7])
    };
    #[cfg(queue_memory)]
    let baseline = crate::allocations::start();
    let mut queue = TextureQueue::with_marks_and_index(Arc::new(queue_marks::QueueMarks::new(count)), indexed);
    let mut order: Vec<u32> = (0..count as u32).collect();
    let mut seed = 982451653_u64;
    for i in (1..order.len()).rev() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        order.swap(i, (seed % (i as u64 + 1)) as usize);
    }
    for (rank, &index) in order.iter().enumerate() {
        install(&mut queue, index, rank, due, waiting, partial, (rank % spread) as u64);
    }
    let probe = Probe { textures: Mutex::new(queue), due_hints: std::array::from_fn(|_| 0.into()) };
    let mut update_ns = 0_u128;
    let mut query_ns = 0_u128;
    let mut checksum = 0_u64;
    let mut updated = 0_usize;
    let mut selected = 0_usize;
    let mut start_index = 0;
    let warmup = 4;
    for round in 0..warmup + iterations {
        let before = Instant::now();
        {
            let mut q = probe.textures.lock().unwrap();
            for _ in 0..churn {
                let rank = start_index % count;
                if spread > 1 && start_index % 4 == 0 {
                    q.remove(order[rank]);
                }
                let offset = ((rank + round) % spread) as u64;
                install(&mut q, order[rank], rank, due, waiting, partial, offset);
                start_index += 1;
            }
        }
        let elapsed_update = before.elapsed().as_nanos();
        let before = Instant::now();
        let (work, census) = std::hint::black_box(probe.texture_slots_due(100, limit));
        let elapsed_query = before.elapsed().as_nanos();
        let oldest = if due == 0 { 0 } else { 90 };
        assert_eq!(census, [count as u64, due as u64, waiting as u64, partial as u64, oldest]);
        assert_eq!(work.len(), due.min(limit));
        if round >= warmup {
            update_ns += elapsed_update;
            query_ns += elapsed_query;
            selected += work.len();
            updated += churn;
        }
        for (index, generation) in work {
            checksum = checksum.rotate_left(11) ^ (u64::from(index) << 32) ^ generation;
        }
    }
    #[cfg(not(queue_memory))]
    println!("{count},{due},{churn},{iterations},{spread},{limit},{indexed},{updated},{selected},{checksum},{update_ns},{query_ns}");
    #[cfg(queue_memory)]
    {
        let (retained, peak) = crate::allocations::snapshot(baseline);
        println!("{count},{due},{churn},{iterations},{spread},{limit},{indexed},{updated},{selected},{checksum},{retained},{peak}");
    }
}
