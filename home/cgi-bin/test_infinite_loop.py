#!/usr/bin/env python3
import cgi
import os
import uuid

UPLOAD_DIR = "/tmp/uploads"
os.makedirs(UPLOAD_DIR, exist_ok=True)

print("Content-Type: text/html")
print("")

if os.environ.get("REQUEST_METHOD", "") != "POST":
    print("<h1>Error: Only POST allowed</h1>")
    exit()

form = cgi.FieldStorage()

if "file" not in form:
    print("<h1>Error: No file part</h1>")
else:
    fileitem = form["file"]
    if fileitem.filename:
        filename = os.path.basename(fileitem.filename)
        # Generate unique filename to avoid overwriting
        filename = f"{uuid.uuid4()}_{filename}"
        filepath = os.path.join(UPLOAD_DIR, filename)

        # Save in chunks to handle large files
        with open(filepath, 'wb') as f:
            while True:
                chunk = fileitem.file.read(8192)
                if not chunk:
                    break
                f.write(chunk)

        print(f"<h1>Upload successful</h1><p>File saved as: {filepath}</p>")
    else:
        print("<h1>Error: Empty filename</h1>")
