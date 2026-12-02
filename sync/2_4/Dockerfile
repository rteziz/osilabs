FROM alpine:3.22 AS build
RUN apk add --no-cache build-base linux-headers
WORKDIR /lab
COPY locks.h locks.c main.c Makefile ./
RUN make

FROM alpine:3.22
WORKDIR /lab
COPY --from=build /lab/locks-demo ./
COPY check.sh ./
CMD ["sh", "check.sh"]
