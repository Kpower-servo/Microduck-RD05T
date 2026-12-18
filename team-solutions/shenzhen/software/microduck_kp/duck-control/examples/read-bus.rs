//! Read-only Dynamixel bus stress test.
//!
//! This intentionally stops below `DynamixelIo::read`: it sends the production Fast Bulk Read
//! request and parses the response, but never loads a policy, writes a target, changes a gain,
//! checks or writes a register, or changes torque. `--mode fast_sync` and `--mode sync` use the
//! two-transaction `0x8A` and `0x82` paths for comparison. Stop `robotd` first so only this process
//! owns the serial port.
//!
//! Run from the workspace root:
//!
//! ```text
//! cargo run --release -p duck-control --example read-bus -- \
//!     --port /dev/ttyS8 --seconds 30 --hz 50
//! ```
//!
//! The summary's packet-loss rate is failed Fast Bulk Read transactions divided by attempted
//! transactions. A timeout means the aggregate response did not complete within the production
//! 30 ms read timeout.

use std::env;
use std::process::ExitCode;
use std::thread;
use std::time::{Duration, Instant};

use duck_control::bus::{DynamixelIo, TickReadMode};
use duck_control::io::RobotIo;

const DEFAULT_PORT: &str = "/dev/ttyS8";
const DEFAULT_SECONDS: f64 = 30.0;
const DEFAULT_HZ: f64 = 50.0;
const DEFAULT_MODE: &str = "fast_bulk";

fn usage(program: &str) {
    eprintln!(
        "usage: {program} [--port DEVICE] [--seconds N] [--hz N] [--mode MODE]\n\
         MODE: fast_bulk | fast_sync | sync\n\
         defaults: --port {DEFAULT_PORT} --seconds {DEFAULT_SECONDS} --hz {DEFAULT_HZ} \
         --mode {DEFAULT_MODE}"
    );
}

fn main() -> ExitCode {
    let mut args = env::args();
    let program = args.next().unwrap_or_else(|| "read-bus".into());
    let mut port = DEFAULT_PORT.to_owned();
    let mut seconds = DEFAULT_SECONDS;
    let mut hz = DEFAULT_HZ;
    let mut mode = DEFAULT_MODE.to_owned();

    while let Some(arg) = args.next() {
        let value = match arg.as_str() {
            "--port" | "--seconds" | "--hz" | "--mode" | "-h" | "--help" => {
                if matches!(arg.as_str(), "-h" | "--help") {
                    usage(&program);
                    return ExitCode::SUCCESS;
                }
                match args.next() {
                    Some(value) => value,
                    None => {
                        eprintln!("{arg} needs a value");
                        usage(&program);
                        return ExitCode::from(2);
                    }
                }
            }
            _ => {
                eprintln!("unknown argument: {arg}");
                usage(&program);
                return ExitCode::from(2);
            }
        };

        let parsed: Result<f64, _> = match arg.as_str() {
            "--port" => {
                port = value;
                continue;
            }
            "--mode" => {
                if !matches!(value.as_str(), "fast_bulk" | "fast_sync" | "sync") {
                    eprintln!("--mode must be fast_bulk, fast_sync or sync; got {value}");
                    return ExitCode::from(2);
                }
                mode = value;
                continue;
            }
            "--seconds" => value.parse(),
            "--hz" => value.parse(),
            _ => unreachable!(),
        };
        let parsed: f64 = match parsed {
            Ok(value) if value.is_finite() && value > 0.0 => value,
            _ => {
                eprintln!("{arg} must be a positive number, got {value}");
                return ExitCode::from(2);
            }
        };
        if arg == "--seconds" {
            seconds = parsed;
        } else {
            hz = parsed;
        }
    }

    let period = Duration::from_secs_f64(1.0 / hz);
    let deadline = Instant::now() + Duration::from_secs_f64(seconds);
    let tick_read = match mode.as_str() {
        "fast_bulk" => TickReadMode::FastBulk,
        "fast_sync" => TickReadMode::FastSync,
        "sync" => TickReadMode::Sync,
        _ => unreachable!("mode was validated"),
    };

    eprintln!(
        "read-only tick: mode={mode} port={port} seconds={seconds:.1} hz={hz:.1}; no policy, \
         targets, gains, register checks or torque writes"
    );
    let mut io = match DynamixelIo::open(&port, true, tick_read, 0.0) {
        Ok(io) => io,
        Err(error) => {
            eprintln!("open {port}: {error}");
            return ExitCode::FAILURE;
        }
    };

    let started = Instant::now();
    let mut attempted = 0u64;
    let mut ok = 0u64;
    let mut failed = 0u64;
    let mut consecutive = 0u64;
    let mut max_consecutive = 0u64;
    let mut next_summary = started + Duration::from_secs(1);

    while Instant::now() < deadline {
        let tick = Instant::now();
        attempted += 1;
        match io.read() {
            Ok(_) => {
                ok += 1;
                consecutive = 0;
            }
            Err(error) => {
                failed += 1;
                consecutive += 1;
                max_consecutive = max_consecutive.max(consecutive);
                if failed <= 10 || failed.is_multiple_of(100) {
                    eprintln!("read {failed} failed: {error}");
                }
            }
        }

        let now = Instant::now();
        if now >= next_summary {
            let loss = 100.0 * failed as f64 / attempted as f64;
            eprintln!(
                "t={:.1}s attempted={attempted} ok={ok} failed={failed} \
                 loss={loss:.2}% consecutive={consecutive} max_consecutive={max_consecutive}",
                started.elapsed().as_secs_f64()
            );
            next_summary = now + Duration::from_secs(1);
        }

        let next = tick + period;
        if let Some(wait) = next.checked_duration_since(Instant::now())
            && !wait.is_zero()
        {
            thread::sleep(wait);
        }
    }

    let elapsed = started.elapsed();
    let loss = if attempted == 0 {
        0.0
    } else {
        100.0 * failed as f64 / attempted as f64
    };
    println!(
        "summary attempted={attempted} ok={ok} failed={failed} loss={loss:.2}% \
         elapsed={:.3}s achieved={:.1}Hz max_consecutive={max_consecutive}",
        elapsed.as_secs_f64(),
        attempted as f64 / elapsed.as_secs_f64()
    );

    if failed == 0 {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}
