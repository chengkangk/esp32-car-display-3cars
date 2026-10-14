"""Run bounded RAM/forward/reverse SD-JPEG diagnostics; reject cancelled runs."""
import argparse
import time
import json
from pathlib import Path
from install_s3_sd_material import Installer
from benchmark_validation import Run


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', default='COM4')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--modes', type=int, nargs='+', choices=(1, 2, 3, 4, 6, 7, 8, 9), default=[1, 2])
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open('xb') as log:
        client = Installer(args.port, log)
        started = False
        try:
            client.command('CARUSB PING', 'PING')
            started = True
            results = []
            for mode in args.modes:
                run = Run(mode)
                client.command(f'CARUSB BENCH {mode}', 'BENCH', mode)
                deadline = time.monotonic() + 23
                complete = False
                while time.monotonic() < deadline:
                    line = client.connection.readline()
                    if not line:
                        continue
                    log.write(line); log.flush()
                    decoded = line.decode(errors='replace')
                    if 'PERF' in decoded or 'error' in decoded.lower():
                        print(decoded.strip(), flush=True)
                    if run.consume(decoded):
                        results.append(run.result)
                        complete = True
                        break
                if not complete:
                    raise TimeoutError('Diagnostic did not complete; benchmark cancelled')
                time.sleep(1)
            args.output.with_suffix('.json').write_text(json.dumps(results, indent=2) + '\n')
        finally:
            try:
                if started:
                    try:
                        client.command('CARUSB BENCH 0', 'BENCH', 0, timeout=3)
                    except Exception as error:
                        print(f'Could not confirm cancellation: {error}', flush=True)
            finally:
                client.connection.close()


if __name__ == '__main__':
    main()
