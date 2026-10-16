root@ubuntu:/home/auo/Desktop/CDMC# sudo cat > /etc/udev/rules.d/99-ftdi-ft4222.rules
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601c", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601d", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601e", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601f", MODE="0666", GROUP="plugdev"
^C
root@ubuntu:/home/auo/Desktop/CDMC# sudo cat  /etc/udev/rules.d/99-ftdi-ft4222.rules
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601c", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601d", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601e", MODE="0666", GROUP="plugdev"
SUBSYSTEM=="usb", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="601f", MODE="0666", GROUP="plugdev"
root@ubuntu:/home/auo/Desktop/CDMC# lsusb | grep -i future
Bus 001 Device 007: ID 0403:601c Future Technology Devices International, Ltd FT4222
root@ubuntu:/home/auo/Desktop/CDMC# sudo udevadm control --reload-rules
root@ubuntu:/home/auo/Desktop/CDMC# sudo udevadm trigger
root@ubuntu:/home/auo/Desktop/CDMC# sudo usermod -aG plugdev $USER