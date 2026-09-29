#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <string.h>
#include <errno.h>
#include <sys/select.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>


/* =========================================================
 * Configuration
 * ========================================================= */

#define DEFAULT_UART "/dev/ttyTHS1"
#define DEFAULT_BAUD B57600

#define PACKET_HEADER 0x46


/* =========================================================
 * UART
 * ========================================================= */

static int uart_open(const char *device)
{
    int fd;

    fd = open(
        device,
        O_RDWR | O_NOCTTY | O_NONBLOCK
    );

    if (fd < 0)
    {
        fprintf(
            stderr,
            "ERROR: Cannot open %s\n",
            device
        );

        fprintf(
            stderr,
            "       %s\n",
            strerror(errno)
        );

        return -1;
    }

    struct termios tty;

    if (tcgetattr(fd, &tty) < 0)
    {
        perror("tcgetattr");

        close(fd);

        return -1;
    }


    /* -----------------------------------------------------
     * Baud rate
     * ----------------------------------------------------- */

    cfsetispeed(
        &tty,
        DEFAULT_BAUD
    );

    cfsetospeed(
        &tty,
        DEFAULT_BAUD
    );


    /* -----------------------------------------------------
     * 8N1
     * ----------------------------------------------------- */

    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;

    tty.c_cflag &= ~PARENB;

    tty.c_cflag &= ~CSTOPB;


    /* -----------------------------------------------------
     * No hardware flow control
     * ----------------------------------------------------- */

    tty.c_cflag &= ~CRTSCTS;


    /* -----------------------------------------------------
     * Enable receiver
     * ----------------------------------------------------- */

    tty.c_cflag |= CREAD;
    tty.c_cflag |= CLOCAL;


    /* -----------------------------------------------------
     * Raw input
     * ----------------------------------------------------- */

    tty.c_lflag &= ~(
        ICANON |
        ECHO |
        ECHOE |
        ISIG
    );


    tty.c_iflag &= ~(
        IXON |
        IXOFF |
        IXANY |
        INLCR |
        ICRNL |
        IGNCR
    );


    tty.c_oflag &= ~OPOST;


    /* -----------------------------------------------------
     * Apply
     * ----------------------------------------------------- */

    if (tcsetattr(
            fd,
            TCSANOW,
            &tty) < 0)
    {
        perror("tcsetattr");

        close(fd);

        return -1;
    }


    /* Clear old data */

    tcflush(
        fd,
        TCIOFLUSH
    );


    printf(
        "UART opened : %s\n",
        device
    );

    printf(
        "Baud rate   : 57600\n"
    );

    printf(
        "Format      : 8N1\n"
    );


    return fd;
}


/* =========================================================
 * RGB Color
 * ========================================================= */

static void update_color(
    Display *display,
    Window window,
    Colormap colormap,
    uint8_t r,
    uint8_t g,
    uint8_t b)
{
    XColor color;

    memset(
        &color,
        0,
        sizeof(color)
    );


    /*
     * X11 使用 16-bit color
     *
     * 8-bit:
     *
     * 255 -> 65535
     * 128 -> 32896
     *
     * 乘 257 即可
     */

    color.red =
        (unsigned short)r * 257;

    color.green =
        (unsigned short)g * 257;

    color.blue =
        (unsigned short)b * 257;

    color.flags =
        DoRed |
        DoGreen |
        DoBlue;


    if (!XAllocColor(
            display,
            colormap,
            &color))
    {
        fprintf(
            stderr,
            "ERROR: XAllocColor failed\n"
        );

        return;
    }


    /* 設定背景 */

    XSetWindowBackground(
        display,
        window,
        color.pixel
    );


    /* 整個視窗重新繪製 */

    XClearWindow(
        display,
        window
    );


    XFlush(
        display
    );


    printf(
        "COLOR -> R=%3u G=%3u B=%3u\n",
        r,
        g,
        b
    );
}


/* =========================================================
 * Create Fullscreen Window
 * ========================================================= */

static Window create_fullscreen_window(
    Display *display,
    int screen)
{
    Window root;

    root =
        RootWindow(
            display,
            screen
        );


    int width =
        DisplayWidth(
            display,
            screen
        );

    int height =
        DisplayHeight(
            display,
            screen
        );


    printf(
        "Virtual display : %d x %d\n",
        width,
        height
    );


    /* -----------------------------------------------------
     * 建立視窗
     * ----------------------------------------------------- */

    Window window =
        XCreateSimpleWindow(
            display,
            root,
            0,
            0,
            width,
            height,
            0,
            BlackPixel(
                display,
                screen
            ),
            BlackPixel(
                display,
                screen
            )
        );


    /* -----------------------------------------------------
     * Keyboard + Exposure
     * ----------------------------------------------------- */

    XSelectInput(
        display,
        window,
        ExposureMask |
        KeyPressMask
    );


    /* -----------------------------------------------------
     * Fullscreen
     * ----------------------------------------------------- */

    Atom wm_state =
        XInternAtom(
            display,
            "_NET_WM_STATE",
            False
        );


    Atom fullscreen =
        XInternAtom(
            display,
            "_NET_WM_STATE_FULLSCREEN",
            False
        );


    XChangeProperty(
        display,
        window,
        wm_state,
        XA_ATOM,
        32,
        PropModeReplace,
        (unsigned char *)&fullscreen,
        1
    );


    /* -----------------------------------------------------
     * 顯示
     * ----------------------------------------------------- */

    XMapRaised(
        display,
        window
    );


    XFlush(
        display
    );


    return window;
}


/* =========================================================
 * Main
 * ========================================================= */

int main(int argc, char *argv[])
{
    const char *uart_device =
        DEFAULT_UART;


    /* -----------------------------------------------------
     * UART device 可以由 command line 指定
     *
     * ./Pattern
     * ./Pattern /dev/ttyTHS1
     * ----------------------------------------------------- */

    if (argc >= 2)
    {
        uart_device =
            argv[1];
    }


    printf(
        "\n"
        "====================================\n"
        "       Jetson UART RGB Pattern\n"
        "====================================\n"
    );


    /* =====================================================
     * Check DISPLAY
     * ===================================================== */

    const char *display_env =
        getenv("DISPLAY");


    if (display_env == NULL ||
        display_env[0] == '\0')
    {
        fprintf(
            stderr,
            "\nERROR: DISPLAY is not set.\n"
        );

        fprintf(
            stderr,
            "You must run this program inside "
            "the virtual desktop terminal.\n\n"
        );

        return -1;
    }


    printf(
        "DISPLAY     : %s\n",
        display_env
    );


    /* =====================================================
     * UART
     * ===================================================== */

    int uart_fd =
        uart_open(
            uart_device
        );


    if (uart_fd < 0)
    {
        fprintf(
            stderr,
            "\n"
            "UART permission problem.\n"
            "\n"
            "Check:\n"
            "  ls -l %s\n"
            "  groups\n"
            "\n",
            uart_device
        );

        return -1;
    }


    /* =====================================================
     * X11
     * ===================================================== */

    Display *display =
        XOpenDisplay(
            display_env
        );


    if (display == NULL)
    {
        fprintf(
            stderr,
            "\n"
            "ERROR: Cannot open X display %s\n",
            display_env
        );

        close(
            uart_fd
        );

        return -1;
    }


    printf(
        "X11 display opened successfully.\n"
    );


    /* =====================================================
     * Screen
     * ===================================================== */

    int screen =
        DefaultScreen(
            display
        );


    /* =====================================================
     * Create fullscreen window
     * ===================================================== */

    Window window =
        create_fullscreen_window(
            display,
            screen
        );


    /* =====================================================
     * Colormap
     * ===================================================== */

    Colormap colormap =
        DefaultColormap(
            display,
            screen
        );


    /* =====================================================
     * 初始黑色
     * ===================================================== */

    update_color(
        display,
        window,
        colormap,
        0,
        0,
        0
    );


    /* =====================================================
     * Keyboard focus
     * ===================================================== */

    XSetInputFocus(
        display,
        window,
        RevertToParent,
        CurrentTime
    );


    XFlush(
        display
    );


    printf(
        "\n"
        "====================================\n"
        "Packet format:\n"
        "\n"
        "  0x46 R G B\n"
        "\n"
        "Examples:\n"
        "\n"
        "  46 FF 00 00 -> RED\n"
        "  46 00 FF 00 -> GREEN\n"
        "  46 00 00 FF -> BLUE\n"
        "  46 FF FF FF -> WHITE\n"
        "  46 00 00 00 -> BLACK\n"
        "\n"
        "Press ESC to exit.\n"
        "====================================\n\n"
    );


    /* =====================================================
     * Packet buffer
     *
     * [0] Header
     * [1] R
     * [2] G
     * [3] B
     * ===================================================== */

    uint8_t packet[4];

    int packet_index = 0;


    /* =====================================================
     * File descriptors
     * ===================================================== */

    int x11_fd =
        ConnectionNumber(
            display
        );


    /* =====================================================
     * Main loop
     * ===================================================== */

    while (1)
    {
        fd_set readfds;

        FD_ZERO(
            &readfds
        );


        FD_SET(
            uart_fd,
            &readfds
        );


        FD_SET(
            x11_fd,
            &readfds
        );


        int max_fd =
            uart_fd > x11_fd
            ? uart_fd
            : x11_fd;


        struct timeval timeout;

        timeout.tv_sec = 0;
        timeout.tv_usec = 100000;


        int ret =
            select(
                max_fd + 1,
                &readfds,
                NULL,
                NULL,
                &timeout
            );


        if (ret < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            perror(
                "select"
            );

            break;
        }


        /* =================================================
         * UART
         * ================================================= */

        if (FD_ISSET(
                uart_fd,
                &readfds))
        {
            uint8_t data[128];

            int len =
                read(
                    uart_fd,
                    data,
                    sizeof(data)
                );


            if (len > 0)
            {
                for (int i = 0;
                     i < len;
                     i++)
                {
                    uint8_t byte =
                        data[i];


                    /* -------------------------------------
                     * 等待 0x46
                     * ------------------------------------- */

                    if (packet_index == 0)
                    {
                        if (byte ==
                            PACKET_HEADER)
                        {
                            packet[0] =
                                byte;

                            packet_index =
                                1;
                        }

                        continue;
                    }


                    /* -------------------------------------
                     * 收 R/G/B
                     * ------------------------------------- */

                    packet[
                        packet_index
                    ] = byte;


                    packet_index++;


                    /* -------------------------------------
                     * 4 bytes 完整
                     * ------------------------------------- */

                    if (packet_index >= 4)
                    {
                        uint8_t r =
                            packet[1];

                        uint8_t g =
                            packet[2];

                        uint8_t b =
                            packet[3];


                        printf(
                            "RX: "
                            "%02X %02X %02X %02X\n",
                            packet[0],
                            r,
                            g,
                            b
                        );


                        /* 更新畫面 */

                        update_color(
                            display,
                            window,
                            colormap,
                            r,
                            g,
                            b
                        );


                        /* 下一個封包 */

                        packet_index =
                            0;
                    }
                }
            }
            else if (len < 0 &&
                     errno != EAGAIN &&
                     errno != EWOULDBLOCK)
            {
                perror(
                    "UART read"
                );

                break;
            }
        }


        /* =================================================
         * X11
         * ================================================= */

        if (FD_ISSET(
                x11_fd,
                &readfds))
        {
            while (
                XPending(display) > 0
            )
            {
                XEvent event;

                XNextEvent(
                    display,
                    &event
                );


                /* -----------------------------------------
                 * ESC
                 * ----------------------------------------- */

                if (event.type ==
                    KeyPress)
                {
                    KeySym key =
                        XLookupKeysym(
                            &event.xkey,
                            0
                        );


                    if (key ==
                        XK_Escape)
                    {
                        printf(
                            "ESC pressed.\n"
                        );

                        goto EXIT;
                    }
                }


                /* -----------------------------------------
                 * Exposure
                 *
                 * 視窗被重新繪製時不做任何事情。
                 * X11 背景色會自動重新繪製。
                 * ----------------------------------------- */

                if (event.type ==
                    Expose)
                {
                    XFlush(
                        display
                    );
                }
            }
        }
    }


EXIT:

    /* =====================================================
     * Cleanup
     * ===================================================== */

    printf(
        "Closing program...\n"
    );


    close(
        uart_fd
    );


    XDestroyWindow(
        display,
        window
    );


    XCloseDisplay(
        display
    );


    printf(
        "Program exit.\n"
    );


    return 0;
}