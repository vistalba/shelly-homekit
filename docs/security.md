# Security

"Settings" → "Security".

## Password

![Password](images/password.png)

Without a password everyone in your network can control the device and install other firmware. The user name is `admin`. HomeKit does not need the password, it has its own encryption.

The connection is not encrypted. The password itself is not sent when you log in, but those of the hotspot and the WiFi are when you set them. Do that at home, not in a public network.

## Lock after wrong passwords

![Log in](images/locked.png)

After a wrong password the device refuses all attempts for 3 seconds, after 5 wrong ones in a row for 5 minutes, even if the password is right. This applies to the address (IP) they came from, others can still log in. HomeKit, wall switches and the button are not affected. A restart of the device ends the lock.

Scripts get the status 429 and the header `Retry-After` during that time.

## Forgotten password

[Reset WiFi and password](troubleshooting.md#resetting-wifi-and-password). It is not possible without access to the device.

## Allowed hosts

![Allowed hosts](images/allowed-hosts.png)

Requests from other web sites that you have open in the browser are rejected. Enter names here only if you use the device by another name, e.g. with a reverse proxy, or from a dashboard on another web site. See [README](../README.md#access-to-the-web-interface) for details.
