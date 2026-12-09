CREATE TABLE IF NOT EXISTS scans (id INTEGER PRIMARY KEY AUTOINCREMENT, ip TEXT NOT NULL, ports TEXT NOT NULL, scanned_at TEXT NOT NULL);
INSERT INTO scans (ip, ports, scanned_at) VALUES ('127.0.0.1', '445/tcp:microsoft-ds, 3000/tcp:ppp, 8081/tcp:blackice-icecap, 9090/tcp:zeus-admin, 10000/tcp:snet-sensor-mgmt', '2026-09-23T11:40:02');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('127.0.0.1', '445/tcp:microsoft-ds, 3000/tcp:ppp, 10000/tcp:snet-sensor-mgmt', '2026-09-23T12:35:41');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('127.0.0.1', '445/tcp:microsoft-ds, 3000/tcp:ppp, 8081/tcp:blackice-icecap, 9090/tcp:zeus-admin, 10000/tcp:snet-sensor-mgmt', '2026-09-23T12:37:59');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('192.168.88.1', '21/tcp:ftp, 23/tcp:telnet, 53/tcp:domain, 80/tcp:http, 139/tcp:netbios-ssn, 445/tcp:microsoft-ds', '2026-09-23T12:36:28');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('192.168.88.181', '22/tcp:ssh, 139/tcp:netbios-ssn, 445/tcp:microsoft-ds, 3389/tcp:ms-wbt-server, 9090/tcp:zeus-admin', '2026-09-23T12:36:35');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('127.0.0.1', '445/tcp:microsoft-ds, 3000/tcp:ppp, 8081/tcp:blackice-icecap, 9090/tcp:zeus-admin, 10000/tcp:snet-sensor-mgmt', '2026-09-23T12:41:03');
INSERT INTO scans (ip, ports, scanned_at) VALUES ('192.168.88.189', '', '2026-09-23T12:41:55');
