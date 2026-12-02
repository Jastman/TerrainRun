"""Upload a file or directory to Cesium ion (create asset -> S3 -> complete -> poll).

The ion token is read at run time from --token-file (default
~/.config/groundtruth/cesium_ion_upload_token), only ever sent to the ion API
as a Bearer header, and never printed or logged. The temporary S3 credentials
ion returns are likewise never printed. Needs boto3.

Examples:
  python3 -B -I ion_upload.py --name "Substation LOD0" --attribution "..." \
      --options '{"sourceType":"3DTILES"}' --zip-dir splat_out/4650529
  python3 -B -I ion_upload.py --name "Telescope frames" \
      --options '{"sourceType":"RASTER_IMAGERY","meshQuality":"Medium","useGpsInfo":false,
                  "outputs":{"cesium3DTiles":true,"gaussianSplats":true}}' \
      --file frames.zip:images.zip
"""
import argparse
import json
import os
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zipfile

API = "https://api.cesium.com"


def _token(path):
    with open(os.path.expanduser(path)) as f:
        return f.read().strip()


def _call(tok, method, url, body=None):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(
        url, data=data, method=method,
        headers={"Authorization": "Bearer " + tok, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            raw = r.read()
            return json.loads(raw) if raw else {}
    except urllib.error.HTTPError as e:
        raise SystemExit("ion HTTP %d on %s %s: %s" % (e.code, method, url.split("?")[0], e.read()[:400].decode("utf8", "replace")))


def zip_dir(src, dst):
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _, files in os.walk(src):
            for fn in sorted(files):
                full = os.path.join(root, fn)
                z.write(full, os.path.relpath(full, src))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--token-file", default="~/.config/groundtruth/cesium_ion_upload_token")
    ap.add_argument("--name", required=True)
    ap.add_argument("--description", default="")
    ap.add_argument("--attribution", default="")
    ap.add_argument("--type", default="3DTILES")
    ap.add_argument("--options", required=True, help="JSON for the ion 'options' object")
    ap.add_argument("--file", action="append", default=[], help="path[:key-in-bucket], repeatable")
    ap.add_argument("--zip-dir", help="zip this directory and upload it as <dirname>.zip")
    ap.add_argument("--wait", action="store_true", help="poll until COMPLETE / error")
    a = ap.parse_args()

    tok = _token(a.token_file)
    uploads = []  # (local path, key)
    tmp = None
    if a.zip_dir:
        tmp = tempfile.mkdtemp(prefix="ionzip_")
        z = os.path.join(tmp, os.path.basename(os.path.normpath(a.zip_dir)) + ".zip")
        zip_dir(a.zip_dir, z)
        uploads.append((z, os.path.basename(z)))
    for spec in a.file:
        p, _, k = spec.partition(":")
        uploads.append((p, k or os.path.basename(p)))
    if not uploads:
        raise SystemExit("nothing to upload (--file or --zip-dir)")

    body = {"name": a.name, "description": a.description, "attribution": a.attribution,
            "type": a.type, "options": json.loads(a.options)}
    r = _call(tok, "POST", API + "/v1/assets", body)
    meta = r["assetMetadata"]
    ids = [meta["id"]] + [x["id"] for x in r.get("additionalAssets", [])]
    print("created asset ids:", ids)

    import boto3  # imported late so --help works without it
    loc = r["uploadLocation"]
    s3 = boto3.client("s3", endpoint_url=loc["endpoint"], region_name="us-east-1",
                      aws_access_key_id=loc["accessKey"], aws_secret_access_key=loc["secretAccessKey"],
                      aws_session_token=loc["sessionToken"])
    for path, key in uploads:
        print("uploading %s (%.1f MB)" % (key, os.path.getsize(path) / 1e6))
        s3.upload_file(path, loc["bucket"], loc["prefix"] + key)
    oc = r["onComplete"]
    _call(tok, "POST" if oc["method"].upper() == "POST" else oc["method"], oc["url"], oc.get("fields"))
    print("upload complete; ion is processing")

    if a.wait:
        pending = set(ids)
        while pending:
            time.sleep(10)
            for i in sorted(pending):
                m = _call(tok, "GET", "%s/v1/assets/%d" % (API, i))
                st = m["status"]
                print("  asset %d: %s %s%%" % (i, st, m.get("percentComplete")))
                if st in ("COMPLETE", "ERROR", "DATA_ERROR"):
                    pending.discard(i)
    return 0


if __name__ == "__main__":
    sys.exit(main())
