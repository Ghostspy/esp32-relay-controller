# Set chamber temp
curl -X POST http://192.168.1.XXX/api/chamber \
  -H "Content-Type: application/json" \
  -d '{"temperature": 50}'

# Toggle fan
curl -X POST http://192.168.1.XXX/api/fan \
  -H "Content-Type: application/json" \
  -d '{"state": true}'

# Toggle LEDs
curl -X POST http://192.168.1.XXX/api/led \
  -H "Content-Type: application/json" \
  -d '{"state": true}'

# Change control mode
curl -X POST http://192.168.1.XXX/api/mode \
  -H "Content-Type: application/json" \
  -d '{"mode": "time-proportional"}'