# Tools

## send_image.py

POST an existing image to the **web service** (`/api/scan`), exactly as the
dashboard does. The web service forwards the file to the pipeline
container, and on success stores a row in `active_visits`.

### Prerequisites

```bash
pip install requests
```

### Usage

```bash
python tools/send_image.py <image_path> --space <SPACE_ID> [--url URL]
```

### Arguments

| Argument  | Default                              | Description                                          |
|-----------|--------------------------------------|------------------------------------------------------|
| `image`   | *(required)*                         | Path to a JPEG or PNG file                           |
| `--space` | *(required)*                         | Parking space to park the detected car in (e.g. A1). Must be currently FREE. |
| `--url`   | `http://localhost:8080/api/scan`     | Web service scan endpoint                            |

### Examples

```bash
# Park a car in A1
python tools/send_image.py plate_cv/data/manual/raw/car01.jpg --space A1

# Remote target
python tools/send_image.py car.jpg --space A2 --url http://192.168.1.50:8080/api/scan
```

### Example output

```
Uploading car01.jpg → http://localhost:8080/api/scan  (spot: A1)
  plate=1234ABC  conf=0.94  entry_ts=2026-05-12T18:43:01+00:00  id=7

Full response: {'pipeline': {...}, 'stored': [...], 'count': 1, 'space_id': 'A1'}
```

### Notes

- If the chosen spot is **already occupied** or the lot is full, the call
  returns **HTTP 409** and nothing is stored. Free a slot via the dashboard's
  *Exit* button (or `POST /api/plates/<id>/exit`) and retry.
- If no plate is detected the call succeeds (HTTP 200) but `stored` is empty
  and **the spot is not occupied** — no side effect.
- Successful entry occupies the linked spot atomically inside `db_service`.
  Exiting later frees it the same way.
