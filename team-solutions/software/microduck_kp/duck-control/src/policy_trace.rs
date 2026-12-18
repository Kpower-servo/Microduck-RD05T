use std::{
    fs::OpenOptions,
    io::{self, BufWriter, Write},
    path::{Path, PathBuf},
    sync::{
        OnceLock,
        atomic::{AtomicU64, Ordering},
        mpsc::{self, SyncSender},
    },
    thread::{self, JoinHandle},
    time::Instant,
};

use crate::{obs::OBS_LEN, policy::Net};

type StateTensor = (Vec<i64>, Vec<f32>);

struct Frame {
    seq: u64,
    t_ns: u128,
    policy: String,
    model: PathBuf,
    obs: [f32; OBS_LEN],
    h_in: Option<StateTensor>,
    c_in: Option<StateTensor>,
}

struct Recorder {
    queue: SyncSender<Option<Frame>>,
    started: Instant,
    sequence: AtomicU64,
    dropped: AtomicU64,
}

static RECORDER: OnceLock<Recorder> = OnceLock::new();

/// Keeps a CSV writer alive until control has stopped and the queue can be drained.
pub struct InputTrace(JoinHandle<io::Result<()>>);

impl InputTrace {
    pub fn start(path: &Path) -> io::Result<Self> {
        let file = OpenOptions::new().create_new(true).write(true).open(path)?;
        let mut writer = BufWriter::new(file);
        write!(writer, "seq,t_ns,policy,model")?;
        for index in 0..OBS_LEN {
            write!(writer, ",obs_{index}")?;
        }
        writeln!(writer, ",h_in_shape,h_in,c_in_shape,c_in")?;
        writer.flush()?;

        let (queue, receiver) = mpsc::sync_channel::<Option<Frame>>(16);
        let worker = thread::Builder::new()
            .name("onnx-input-csv".into())
            .spawn(move || {
                while let Ok(Some(frame)) = receiver.recv() {
                    write!(writer, "{},{},{},", frame.seq, frame.t_ns, frame.policy)?;
                    csv_text(&mut writer, &frame.model.to_string_lossy())?;
                    for value in frame.obs {
                        write!(writer, ",{value}")?;
                    }
                    csv_tensor(&mut writer, frame.h_in)?;
                    csv_tensor(&mut writer, frame.c_in)?;
                    writeln!(writer)?;
                }
                writer.flush()
            })?;
        if RECORDER
            .set(Recorder {
                queue,
                started: Instant::now(),
                sequence: AtomicU64::new(0),
                dropped: AtomicU64::new(0),
            })
            .is_err()
        {
            return Err(io::Error::new(
                io::ErrorKind::AlreadyExists,
                "ONNX input trace already started",
            ));
        }
        Ok(Self(worker))
    }

    pub fn finish(self) -> io::Result<()> {
        let recorder = RECORDER.get().expect("trace was started");
        let _ = recorder.queue.send(None);
        self.0
            .join()
            .map_err(|_| io::Error::other("ONNX input trace writer panicked"))??;
        tracing::info!(
            frames = recorder.sequence.load(Ordering::Relaxed),
            dropped = recorder.dropped.load(Ordering::Relaxed),
            "ONNX input trace finished"
        );
        Ok(())
    }
}

fn csv_text(writer: &mut impl Write, value: &str) -> io::Result<()> {
    write!(writer, "\"{}\"", value.replace('"', "\"\""))
}

fn csv_tensor(writer: &mut impl Write, tensor: Option<StateTensor>) -> io::Result<()> {
    let Some((shape, values)) = tensor else {
        return write!(writer, ",,");
    };
    write!(writer, ",")?;
    csv_text(writer, &serde_json::to_string(&shape)?)?;
    write!(writer, ",")?;
    csv_text(writer, &serde_json::to_string(&values)?)
}

pub(crate) fn record(
    model: &Path,
    policy: Option<Net>,
    obs: &[f32],
    state: impl FnOnce() -> (Option<StateTensor>, Option<StateTensor>),
) {
    let Some(recorder) = RECORDER.get() else {
        return;
    };
    let seq = recorder.sequence.fetch_add(1, Ordering::Relaxed);
    let t_ns = recorder.started.elapsed().as_nanos();
    let (h_in, c_in) = state();
    let frame = Frame {
        seq,
        t_ns,
        policy: policy.map_or_else(|| "Warmup".into(), |net| format!("{net:?}")),
        model: model.to_owned(),
        obs: obs.try_into().expect("validated observation width"),
        h_in,
        c_in,
    };
    if recorder.queue.try_send(Some(frame)).is_err() {
        recorder.dropped.fetch_add(1, Ordering::Relaxed);
    }
}
