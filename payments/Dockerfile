FROM ghcr.io/userver-framework/ubuntu-22.04-userver-pg:latest

WORKDIR /app
COPY CMakeLists.txt ./
COPY src ./src
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j2

COPY configs/static_config.yaml /app/configs/static_config.yaml
COPY configs/secdist.json /app/configs/secdist.json

ENTRYPOINT []
EXPOSE 8080
CMD ["/app/build/vyshmarket-payments", "-c", "/app/configs/static_config.yaml"]
