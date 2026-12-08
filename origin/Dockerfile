# Lapidary Home origin — relays Lapidary Home bridges to the app (home.lapidary.me)
FROM docker.io/library/golang:1.27-alpine AS build
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download
COPY cmd ./cmd
COPY internal ./internal
COPY SOURCE-VERSION ./
RUN CGO_ENABLED=0 go build -trimpath -ldflags="-s -w -X main.version=$(cat SOURCE-VERSION)" -o /lh-origin ./cmd/lh-origin

FROM docker.io/library/alpine:3.23
RUN apk add --no-cache ca-certificates tzdata && adduser -D -H -u 10070 lhome && install -d -o lhome -g lhome -m 700 /data
COPY --from=build /lh-origin /usr/local/bin/lh-origin
ENV LH_ADDR=:8080 LH_DATA=/data TZ=Europe/Istanbul GOMEMLIMIT=96MiB
USER lhome
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=5s CMD ["/usr/local/bin/lh-origin", "health"]
ENTRYPOINT ["/usr/local/bin/lh-origin"]
CMD ["serve"]
