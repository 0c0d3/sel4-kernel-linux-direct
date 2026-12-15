#!/tmp/opencode/sel4-direct3/verify-final/venv/bin/python3
import sys
from lxml import etree

args = sys.argv[1:]
schema_path = None
files = []
skip_next = False
i = 0
while i < len(args):
    a = args[i]
    if skip_next:
        skip_next = False
        i += 1
        continue
    if a == "--schema" and i + 1 < len(args):
        schema_path = args[i + 1]
        i += 2
        continue
    if a in ("--dtdvalid", "--schemavalid") and i + 1 < len(args):
        # Fallback: treat DTD/schema-valid target like --schema if it looks like a file
        schema_path = args[i + 1]
        i += 2
        continue
    if a.startswith("-"):
        i += 1
        continue
    files.append(a)
    i += 1

schema = None
if schema_path:
    try:
        schema = etree.XMLSchema(etree.parse(schema_path))
    except Exception as exc:
        print(f"xmllint shim: failed to load schema {schema_path}: {exc}", file=sys.stderr)
        sys.exit(1)

rc = 0
for f in files:
    try:
        doc = etree.parse(f)
    except Exception as exc:
        print(f"{f}: {exc}", file=sys.stderr)
        rc = 1
        continue
    if schema is not None:
        if schema.validate(doc):
            print(f"{f} validates", file=sys.stderr)
        else:
            print(f"{f} fails to validate", file=sys.stderr)
            for err in schema.error_log:
                print(f"{f}:{err.line}: {err.message}", file=sys.stderr)
            rc = 1
sys.exit(rc)
