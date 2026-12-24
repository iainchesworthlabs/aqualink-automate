**WebSocket, MQTT and serial messages are sent when they are queued.** The main loop no longer checks each connection for messages to send; it only reads the serial port.
