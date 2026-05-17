FROM python:3.9-slim

# libgl1 + libglib needed by OpenCV / ultralytics for image I/O
RUN apt-get update && apt-get install -y --no-install-recommends \
    libgl1 \
    libglib2.0-0 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

COPY app.py .

EXPOSE 5000

# plate_cv is mounted as a volume at /plate_cv — install it editable, then run
CMD ["sh", "-c", "pip install -q -e /plate_cv && python app.py"]
