package com.genymobile.scrcpy.control;

public final class DeviceMessage {

    public static final int TYPE_CLIPBOARD = 0;
    public static final int TYPE_ACK_CLIPBOARD = 1;
    public static final int TYPE_UHID_OUTPUT = 2;
    public static final int TYPE_UHID_SET_REPORT = 3;

    private int type;
    private String text;
    private long sequence;
    private int id;
    private byte[] data;
    private int requestId;
    private int reportId;
    private int reportType;

    private DeviceMessage() {
    }

    public static DeviceMessage createClipboard(String text) {
        DeviceMessage event = new DeviceMessage();
        event.type = TYPE_CLIPBOARD;
        event.text = text;
        return event;
    }

    public static DeviceMessage createAckClipboard(long sequence) {
        DeviceMessage event = new DeviceMessage();
        event.type = TYPE_ACK_CLIPBOARD;
        event.sequence = sequence;
        return event;
    }

    public static DeviceMessage createUhidOutput(int id, byte[] data) {
        DeviceMessage event = new DeviceMessage();
        event.type = TYPE_UHID_OUTPUT;
        event.id = id;
        event.data = data;
        return event;
    }

    public static DeviceMessage createUhidSetReport(int id, int requestId, int reportId, int reportType, byte[] data) {
        DeviceMessage event = new DeviceMessage();
        event.type = TYPE_UHID_SET_REPORT;
        event.id = id;
        event.requestId = requestId;
        event.reportId = reportId;
        event.reportType = reportType;
        event.data = data;
        return event;
    }

    public int getType() {
        return type;
    }

    public String getText() {
        return text;
    }

    public long getSequence() {
        return sequence;
    }

    public int getId() {
        return id;
    }

    public byte[] getData() {
        return data;
    }

    public int getRequestId() {
        return requestId;
    }

    public int getReportId() {
        return reportId;
    }

    public int getReportType() {
        return reportType;
    }
}
