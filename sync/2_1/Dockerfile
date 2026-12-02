FROM debian:bookworm-slim
RUN apt-get update \
    && apt-get install -y --no-install-recommends gcc libc6-dev cmake make \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /lab
COPY Makefile queue*.c queue.h run-tests.sh ./
RUN make
CMD ["./queue-example"]
