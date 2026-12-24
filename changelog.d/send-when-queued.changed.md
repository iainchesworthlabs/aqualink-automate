**The app sends WebSocket, MQTT, and serial messages immediately.** The main loop no longer examines each connection for messages to send. It only reads the serial port.
