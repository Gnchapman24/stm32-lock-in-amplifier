import pytest

from lockin_host.ports import PortInfo, PortNotFoundError, find_stlink_port

SN = "0123456789ABCDEF01234567"


def _st(dev, sn):
    return PortInfo(dev, "STLink VCP", 0x0483, 0x374B, sn)


def test_serial_match():
    ports = [_st("COM3", "OTHER"), _st("COM8", SN)]
    assert find_stlink_port(serial_number=SN, ports=ports) == "COM8"


def test_serial_mismatch_single_stlink_falls_back(capsys):
    ports = [_st("COM8", "B&36F901B&0&1")]
    assert find_stlink_port(serial_number=SN, ports=ports) == "COM8"
    assert "warning" in capsys.readouterr().err


def test_serial_mismatch_multiple_stlinks_raises():
    ports = [_st("COM3", "X"), _st("COM8", "Y")]
    with pytest.raises(PortNotFoundError):
        find_stlink_port(serial_number=SN, ports=ports)


def test_explicit_port_wins():
    assert find_stlink_port(serial_number=SN, explicit_port="COM9", ports=[]) == "COM9"
