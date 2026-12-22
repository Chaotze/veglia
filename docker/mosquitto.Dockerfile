# Veglia Mosquitto broker image: bake the config into the image so compose
# does not depend on a host bind mount (which can be unreadable on macOS).
FROM eclipse-mosquitto:2
COPY mosquitto/mosquitto.conf /mosquitto/config/mosquitto.conf
RUN chmod 644 /mosquitto/config/mosquitto.conf
