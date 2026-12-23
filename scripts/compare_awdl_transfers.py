#!/usr/bin/env python3
"""Compare AirDrop results and awdl0 intervals without exporting peer identifiers.

Run after analyze_awdl_diag.py. Pass diagnostic ZIPs or directories containing
them and --out DIR. Rates use decimal MB. TX/RX are relative to the Mac.
A success in each direction in one capture need not involve the same peer,
radio conditions or file. Interface counters are never counted as successes.
"""
import argparse
import csv
import re
import zipfile
from concurrent.futures import ProcessPoolExecutor
from datetime import datetime
from pathlib import Path

from analyze_awdl_diag import parse_props, tx_samples

STAMP = re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d(?:\.\d+)?)')
REQUEST = re.compile(r'\] (Received|Sending) (ASK|UPLOAD) request(?= |$)', re.I)
METRIC = "MetricEvent 'com.apple.sharing.AirDrop.TransferResult'"
SLOTS = re.compile(r'changed its channel sequence to ((?:\d+\s+){15}\d+)\b')
RELEVANT = re.compile(rb'AirDrop.TransferResult|FileTransferSucceeded|AWDL ON:\[infra|changed its channel sequence to |'
                      rb'bytes in/out: |airdrop.send-finish|Invocations6Cancel:|(?:Received|Sending) (?:ASK|UPLOAD) request|outside bubble|sendUnicastMI ERROR|Starting passive scan')


def number(s, key):
    m = re.search(r'\b' + key + r'=(\d+)', s)
    return int(m[1]) if m else None


def counter_delta(before, after, key):
    b, a = before.get(key, ''), after.get(key, '')
    if a.isdigit() and b.isdigit() and int(a) >= int(b):
        return int(a) - int(b)
    return None


def parse_live(lines, name):
    """Keep requests even when sharingd never posts a result."""
    actions, results, plans, infra = [], [], [], []
    connections, finishes = [], []
    last_cancel = None
    counts = dict(succeeded_logs=0, outside_bubble_logs=0, umi_errors=0, ble_scan_starts=0)
    for n, raw in enumerate(lines, 1):
        if not RELEVANT.search(raw):
            continue
        if raw.lstrip().startswith(b'bytes in/out:'):
            # A unified-log network summary spans multiple lines. Do not carry
            # the interface over from another process or an older connection.
            first = n - 2
            while first >= 0 and lines[first].startswith((b' ', b'\t')):
                first -= 1
            if first >= 0 and b'sharingd[' in lines[first]:
                record = b' '.join(lines[first:n]).decode('utf-8', 'replace')
                stamp = STAMP.match(record)
                stats = re.search(r'bytes in/out: (\d+)/(\d+)', record)
                iface = re.search(r'Connected Path: .*?interface: (\w+)', record)
                duration = re.search(r'Duration: ([.\d]+)s', record)
                if stamp and stats and iface and duration:
                    connections.append(dict(capture=name, time=stamp[1], line=n,
                                            interface=iface[1], seconds=duration[1],
                                            bytes_in=int(stats[1]), bytes_out=int(stats[2])))
            continue
        line = raw.decode('utf-8', 'replace')
        stamp = STAMP.match(line)
        if not stamp:
            continue
        time = stamp[1]
        counts['succeeded_logs'] += 'FileTransferSucceeded' in line
        counts['outside_bubble_logs'] += 'outside bubble' in line
        counts['umi_errors'] += 'sendUnicastMI ERROR' in line
        counts['ble_scan_starts'] += 'Starting passive scan' in line
        m = re.search(r'AWDL ON:\[infra\((\d+)\)', line)
        if m:
            infra.append((time, n, int(m[1])))
        m = SLOTS.search(line)
        if m:
            slots = m[1].split()
            plans.append(dict(capture=name, time=time, line=n, slots44=slots.count('44'),
                              slots149=slots.count('149'), slots6=slots.count('6'), sequence=' '.join(slots)))
        m = REQUEST.search(line)
        if m and 'sharingd[' in line:
            direction = 'RX' if m[1].lower() == 'received' else 'TX'
            stage = m[2].upper()
            if not actions or (time, direction, stage) != actions[-1][:3]:
                actions.append((time, direction, stage, n))
        if 'Invocations6Cancel:' in line and ' START ' in line:
            last_cancel = n
        if "MetricEvent 'com.apple.sharing.airdrop.send-finish'" in line:
            # send-finish result=0 also occurs on large transfers stopped by the user.
            meta = dict(re.findall(r'"(size|transport|result|failureSubType|askFinishedMS|helloFinishedMS)"'
                                   r'\s*:\s*"?([\w.-]+)', line))
            finishes.append(dict(capture=name, time=time, line=n, prior_cancel_line=last_cancel,
                                 size=meta.get('size'), transport=meta.get('transport'), result=meta.get('result'),
                                 subtype=meta.get('failureSubType'), ask_ms=meta.get('askFinishedMS'),
                                 hello_ms=meta.get('helloFinishedMS')))
            last_cancel = None
        if METRIC not in line:
            continue
        fields = dict(re.findall(r'"(sender|totalBytesBucket|bytesPerSec|success)"\s*:\s*"?([\w.]+)', line))
        if fields.get('sender') not in ('0', '1') or fields.get('success') not in ('true', 'false'):
            continue
        direction = 'TX' if fields['sender'] == '1' else 'RX'
        speed = fields.get('bytesPerSec', '')
        results.append(dict(capture=name, time=time, line=n, direction=direction,
                            success=int(fields['success'] == 'true'), bucket=fields.get('totalBytesBucket'),
                            bytes_per_sec=int(speed) if speed.isdigit() else None))
    for result in results:
        # Nearest preceding request is context only. Parallel transfers cannot
        # be correlated by private transfer IDs in the redacted system log.
        end = result['time']
        start = next((a for a in reversed(actions) if a[3] <= result['line'] and
                      a[1] == result['direction'] and a[2] == 'UPLOAD'), None)
        result['prior_upload'] = start[0] if start else None
        result['upload_line'] = start[3] if start else None
        sta = next((i for i in reversed(infra) if i[1] <= result['line']), None)
        result['infra'] = sta[2] if sta else None
        result['infra_line'] = sta[1] if sta else None
        result['infra_age_s'] = round((datetime.fromisoformat(end) -
                                      datetime.fromisoformat(sta[0])).total_seconds(), 3) if sta else None
        result['sequence_lines'] = ' '.join(str(p['line']) for p in plans
                                             if start and start[3] <= p['line'] <= result['line'])
    requests = [dict(capture=name, time=t, direction=d, stage=s, line=n) for t, d, s, n in actions]
    return counts, requests, results, plans, infra, connections, finishes


def parse_intervals(lines, name, infra):
    """Use only consecutive Link rows in one counter epoch, not IPv6 aliases."""
    rows = []
    current = None
    for n, raw in enumerate(lines, 1):
        line = raw.decode('utf-8', 'replace')
        m = STAMP.match(line)
        if m:
            current = dict(time=m[1])
            rows.append(current)
        elif current is not None and line.startswith('awdl0 '):
            f = line.split()
            if len(f) >= 10 and f[2].startswith('<Link#') and f[6].isdigit() and f[9].isdigit():
                current.update(line=n, rx=int(f[6]), tx=int(f[9]), link=f[2])
        elif current is not None and '"AWDL' in line:
            if '"AWDLListener" =' in line or '"AWDLQueues" =' in line:
                current['ch'] = number(line, 'chan')
            elif '"AWDLPeerCalib" =' in line:
                current['frames'] = number(line, 'frames')
                current['calibrated'] = number(line, 'calibrated')
            elif '"AWDLPeerChanSeq" =' in line:
                seq = line.split(' = ')[-1].strip('" ').split()
                if len(seq) == 16:
                    current['slots'] = seq.count('44')
            elif '"AWDLAdvertisedChanSeq" =' in line:
                seq = line.split(' = ')[-1].strip('" ').split()
                if len(seq) == 16:
                    current['local'] = seq.count('44')
    for a, b in zip(rows, rows[1:]):
        if 'link' not in a or a['link'] != b.get('link'):
            continue
        seconds = (datetime.fromisoformat(b['time']) - datetime.fromisoformat(a['time'])).total_seconds()
        rx, tx = b['rx'] - a['rx'], b['tx'] - a['tx']
        if seconds <= 0 or min(rx, tx) < 0:
            continue
        channels = sorted({i[2] for i in infra if a['time'] <= i[0] < b['time']})
        yield dict(capture=name, start=a['time'], end=b['time'], seconds=seconds,
                   start_line=a['line'], end_line=b['line'], rx_bytes=rx, tx_bytes=tx,
                   rx_MB_s=round(rx/seconds/1e6, 6), tx_MB_s=round(tx/seconds/1e6, 6),
                   start_channel=a.get('ch'), end_channel=b.get('ch'),
                   peer44_start=a.get('slots'), peer44_end=b.get('slots'),
                   local44_start=a.get('local'), local44_end=b.get('local'),
                   cal_frames_end=b.get('frames'), calibrated_end=b.get('calibrated'),
                   infra_observed=' '.join(map(str, channels)))


def udp_bursts(lines, timeline, name):
    """Group large UDP datagrams on each awdl0 flow. These are host timestamps."""
    local = set(re.findall(rb'^awdl0\s+\d+\s+<Link#\d+>\s+(\S+)', timeline, re.M))
    if not local:
        return
    pattern = re.compile(rb'^\d+-\d+-\d+ (\d\d):(\d\d):(\d\d)\.(\d{6}) (\S+) > (\S+), .*?'
                         rb'\.(\d+) > \S+\.(\d+): UDP, length (\d+)')
    flows = {}
    for n, line in enumerate(lines, 1):
        match = pattern.match(line)
        if not match:
            continue
        h, minute, sec, us, src, dst, sport, dport, length = match.groups()
        if (src in local) == (dst in local) or int(length) < 1000:
            continue
        now = ((int(h)*60 + int(minute))*60 + int(sec))*1000000 + int(us)
        key = (src, dst, sport, dport)
        prev = flows.get(key)
        stamp = line[:26].decode('ascii')
        if prev is None or now - prev[0] >= 250000 or now < prev[0]:
            if prev:
                yield prev[1]
            row = dict(capture=name, direction='TX' if src in local else 'RX',
                       start=stamp, start_line=n, datagrams=0, udp_bytes=0,
                       prior_gap_ms=(now - prev[0])/1000 if prev and now >= prev[0] else None)
        else:
            row = prev[1]
        row['end'] = stamp
        row['end_line'] = n
        row['datagrams'] += 1
        row['udp_bytes'] += int(length)
        flows[key] = now, row
    for _, row in flows.values():
        yield row


def parse_archive(path):
    with zipfile.ZipFile(path) as z:
        members = set(z.namelist())

        def read(member):
            return z.read(member).decode('utf-8', 'replace') if member in members else ''

        after = read('after.txt')
        b, a = parse_props(read('before.txt')), parse_props(after)
        country = re.search(r'^\s*Country Code\s*:\s*([A-Z]{2})', after, re.M)
        coex = re.search(r'(?:^|\s)(-?itlawdlcoex(?:=\d+)?)(?=\s|$)', read('environment.txt'))
        counts, requests, results, plans, infra, connections, finishes = parse_live(
            z.read('live.txt').splitlines() if 'live.txt' in members else [], path.name)
        timeline = z.read('timeline.txt') if 'timeline.txt' in members else b''
        intervals = list(parse_intervals(timeline.splitlines(), path.name, infra))
        samples = []
        for us, kind, value in tx_samples(b, a, timeline):
            fields = dict(re.findall(r'\b(\w+)=(0x[0-9a-fA-F]+|\d+)\b', value))
            fields.pop('us', None)
            samples.append(dict(capture=path.name, us=us, kind=kind, **fields))
        bursts = []
        if 'awdl-transport.txt' in members:
            with z.open('awdl-transport.txt') as traffic:
                bursts = sorted(udp_bursts(traffic, timeline, path.name), key=lambda b: b['start_line'])
    ok = [r for r in results if r['success']]
    first = requests[0] if requests else {}
    first_upload = next((r for r in requests if r['stage'] == 'UPLOAD'), {})
    run = dict(capture=path.name, driver=a.get('AirportItlwm-Commit', '').strip('"'),
               live=int('live.txt' in members), intervals=len(intervals), first_request=first.get('direction'),
               request_line=first.get('line'), first_upload=first_upload.get('direction'),
               upload_line=first_upload.get('line'), both=int(len({r['direction'] for r in ok}) == 2),
               successes=' '.join(r['direction'] for r in ok), failed_metrics=len(results)-len(ok),
               **counts)
    run['mcc'] = next(iter(re.findall(r'mcc=([A-Z0-9]{2})', a.get('AirportItlwm-ChanProfile', ''))), None)
    run['firmware_mcc'] = a.get('AirportItlwm-FirmwareMCC', '').strip('"')
    run['country_after'] = country[1] if country else None
    run['coex_arg'] = coex[1] if coex else None
    run['coex'] = a.get('AWDLCoexMode')
    for key in ('channel', 'width'):
        run['activation_' + key] = number(a.get('AWDLActivationState', ''), key)
    run['max_peer44'] = max((p['slots44'] for p in plans), default=None)
    for channel in (6, 44, 149):
        run[f'rx_uc_{channel}'] = counter_delta(b, a, f'AWDLRxUcChan{channel}')
    for key in ('AWDLDataTx', 'AWDLDataTxAmsdu', 'AWDLDataTxNotCommon', 'AWDLTxCompletionFails',
                'AWDLCoexStaLinkSuspendCount', 'AWDLCoexRewidthCount', 'AirportItlwm-FirmwareErrorCount'):
        run[key] = counter_delta(b, a, key)
    return run, requests, results, plans, intervals, connections, finishes, bursts, samples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path, nargs='+')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    paths = sorted({p.resolve() for arg in args.inputs
                    for p in (arg.glob('EricWirelessDiagnostics-*.zip') if arg.is_dir() else [arg])})
    if not paths or len({p.name for p in paths}) != len(paths):
        parser.error('Provide one or more captures with distinct filenames')
    tables = {k: [] for k in ('captures', 'requests', 'results', 'peer_plans', 'intervals',
                                'connections', 'send_finish', 'udp_bursts', 'tx_samples')}
    with ProcessPoolExecutor(max_workers=min(4, len(paths))) as workers:
        for run, *records in workers.map(parse_archive, paths):
            tables['captures'].append(run)
            for table, rows in zip(list(tables.values())[1:], records):
                table.extend(rows)
    both = {run['capture']: run for run in tables['captures'] if run['both']}
    tables['bidirectional'] = [
        {**result, **{k: both[result['capture']][k] for k in
                      ('driver', 'first_request', 'first_upload', 'country_after', 'activation_channel',
                       'activation_width', 'max_peer44', 'rx_uc_6', 'rx_uc_44', 'rx_uc_149')}}
        for result in tables['results'] if result['capture'] in both and result['success']
    ]
    args.out.mkdir(parents=True, exist_ok=True)
    for name, rows in tables.items():
        with (args.out / (name + '.csv')).open('w', encoding='utf-8-sig', newline='') as f:
            if rows:
                columns = list(rows[0])
                if name == 'tx_samples':
                    columns = list(dict.fromkeys(k for row in rows for k in row))
                writer = csv.DictWriter(f, fieldnames=columns)
                writer.writeheader()
                writer.writerows(rows)
        print(name, len(rows))
    print('Both directions completed:', len(both))


if __name__ == '__main__':
    main()
